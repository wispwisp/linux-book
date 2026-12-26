# Трассировка и наблюдаемость

## Общая картина

Ядро (kernel) выполняет миллионы функций в секунду, и почти всё, что
в нём происходит, снаружи не видно. `/proc` и `/sys` показывают
состояние — сколько памяти (memory) свободно, сколько раз сработало прерывание
(interrupt), — но не отвечают на вопросы «почему этот `read()` занял
40 мс», «какая функция ядра съедает процессор (CPU)», «кто будит этот
поток (thread) тысячу раз в секунду». На такие вопросы отвечает
**трассировка** (tracing) — запись событий в момент, когда они
происходят, — и **профилирование** (profiling) — статистика того, где
проходит время. Вместе с метриками их называют наблюдаемостью
(observability). Эта глава — о том, как ядро Linux 7.0 устроено, чтобы
за ним можно было наблюдать, не останавливая и не пересобирая его.

Все механизмы наблюдения решают одну задачу: **выполнить наш код в
нужной точке чужого кода**. Различаются они тем, где находится точка
и как туда попадает управление.

- **Статические точки** заложены в код при сборке. **Tracepoint** —
  именованное место в исходниках ядра (`sched_switch`,
  `sys_enter_openat`, `block_rq_issue`), где вызывается
  `trace_<имя>()`. Пока к точке никто не подключён, на её месте стоит
  инструкция NOP, которую ядро умеет превращать в переход (механизм
  static keys). Вторая статическая инструментация — вызов
  `__fentry__` в начале **каждой** функции ядра: компилятор вставляет
  его по флагу `-pg -mfentry`, а ядро при загрузке заменяет все эти
  вызовы на NOP и включает обратно только для тех функций, которые
  трассируют.
- **Динамические точки** ставятся в работающий код. **Kprobe** —
  инструкция `int3` (breakpoint), записанная поверх любой инструкции
  ядра; **uprobe** — то же самое в коде программы в user space.
  Процессор выполняет `int3`, попадает в ядро, ядро вызывает
  обработчик и затем исполняет вытесненную инструкцию.

Над точками стоят несколько **потребителей**, и это источник
путаницы: одно и то же событие можно получить разными
инструментами.

```text
  user space:  trace-cmd     perf          bpftrace, bpftool, libbpf
                  │            │                  │
  ─────────── tracefs ── perf_event_open(2) ── bpf(2) ──────────────
                  │            │                  │
  ядро:        ftrace      perf_events          eBPF
            (ring buffer)  (PMU, mmap-буфер)  (verifier, JIT, maps)
                  │            │                  │
                  └────────────┼──────────────────┘
                               │ подключаются к
         ┌───────────┬─────────┼────────────┬──────────────┐
    tracepoints  fentry/NOP  kprobes     uprobes     счётчики PMU
    (static key) (ftrace)   (int3, jmp)  (int3)    (переполнение,
                                                         NMI)
```

**ftrace** — подсистема трассировки, встроенная в ядро и управляемая
через файловую систему (file system) **tracefs** (`/sys/kernel/tracing`). Запись
слова `function` в файл `current_tracer` включает вызов обработчика
в начале каждой функции ядра; `function_graph` дополнительно ловит
возврат из функции и показывает дерево вызовов с длительностями.
Записи складываются в per-CPU кольцевой буфер (ring buffer) в памяти
ядра, откуда их читают через файлы `trace` и `trace_pipe`. Через
tracefs же включаются tracepoints (каталог `events/`) и создаются
динамические события — kprobe, uprobe, fprobe — простой записью
строки в `kprobe_events` или `uprobe_events`. Утилита **trace-cmd**
— удобная оболочка над tracefs: она настраивает те же файлы и
сохраняет буфер в файл `trace.dat`.

**perf_events** — вторая подсистема, выросшая из поддержки
аппаратных счётчиков процессора. В CPU есть **PMU** (Performance
Monitoring Unit) — блок регистров-счётчиков, которые считают такты,
инструкции, промахи кэша. Системный вызов (system call)
`perf_event_open(2)` создаёт объект «событие», привязанный к задаче (task)
или к CPU, и возвращает file descriptor. Событие можно **считать**
(`perf stat` читает итоговые значения) или **сэмплировать**: счётчик
настраивается так, чтобы переполниться через N событий, переполнение
вызывает прерывание (на x86 — NMI), и обработчик записывает в
отображаемый в память (`mmap`) буфер адрес инструкции, стек вызовов
и другие данные. Так работает `perf record`: статистика таких
сэмплов и есть профиль. Кроме аппаратных, perf умеет программные
события ядра, tracepoints, kprobes и uprobes — они тоже открываются
через `perf_event_open()`.

**eBPF** — третья и самая гибкая подсистема. Программа eBPF — байткод
для виртуальной машины ядра с 11 регистрами. Пользователь загружает
её системным вызовом `bpf(2)`; **verifier** — статический анализатор
— проходит все пути программы и доказывает, что она завершится, не
выйдет за границы памяти и вызывает только разрешённые функции;
затем **JIT** переводит байткод в машинный код x86-64. Программа
подключается к tracepoint, kprobe, uprobe, к входу и выходу функции
(fentry/fexit через BPF trampoline), к событию perf и ко многим
не связанным с трассировкой местам — сокетам, сетевым интерфейсам,
хукам LSM (см. главу 22), планировщику (scheduler, см. главу 7). Свои
данные программа хранит в **maps** — хеш-таблицах, массивах,
кольцевых буферах в памяти ядра, доступных и из user space.
Агрегация происходит прямо в ядре: вместо миллиона событий наружу
уходит готовая гистограмма. Типы ядра программе известны из **BTF**
— компактного описания всех структур ядра, лежащего в
`/sys/kernel/btf/vmlinux`. **bpftrace** — язык высокого уровня,
который компилирует однострочник вроде
`kprobe:do_sys_openat2 { @[comm] = count(); }` в программу eBPF,
загружает её и печатает результат.

Механизмы нижнего уровня общие. Kprobe на первой инструкции функции
не пишет `int3`, а использует ту же точку `__fentry__`, что и ftrace.
BPF trampoline для fentry подключается через ftrace. Tracepoint,
включённый через perf или eBPF, использует тот же static key, что и
tracefs. Поэтому глава идёт снизу вверх:

1. Сначала — зачем всё это нужно и чем трассировка отличается от
   метрик и профилей; кто имеет право наблюдать за ядром
   (`perf_event_paranoid`, `CAP_PERFMON`, `CAP_BPF`).
2. Затем — как ядро подготовлено к трассировке на уровне машинного
   кода: вызов `__fentry__`, таблица `__mcount_loc`, правка
   работающего кода через `int3`, static keys. Всё это мы повторим
   в user space программой, которая трассирует сама себя.
3. ftrace и tracefs: трассировщики function и function_graph,
   `ftrace_ops`, кольцевой буфер, чтение и фильтрация.
4. Tracepoints: макрос `TRACE_EVENT`, файлы событий, фильтры,
   triggers и гистограммы; собственный tracepoint в модуле (module).
5. trace-cmd как оболочка над tracefs.
6. perf_events: `perf_event_open()`, PMU, счётчики и
   мультиплексирование, сэмплирование, mmap-буфер, `perf record` и
   `perf report`.
7. kprobes, kretprobes, fprobe и uprobes: точка останова, выполнение
   вытесненной инструкции, оптимизации.
8. eBPF: набор инструкций, verifier, JIT, maps, program types,
   helpers и kfuncs, BTF и CO-RE; программа, собранная из инструкций
   вручную; bpftrace.

Граница user space и ядра здесь проходит по трём интерфейсам: файлы
tracefs, `perf_event_open()` с `mmap()`-буфером и `bpf()` с maps. Всё,
что делает `trace-cmd`, `perf` или `bpftrace`, сводится к операциям
над ними, и в каждом разделе мы будем смотреть именно на этот уровень.
Большинство команд главы требуют прав root (точнее — `CAP_PERFMON`,
`CAP_BPF` или `CAP_SYS_ADMIN`); программы, которые работают без них,
мы запускаем от обычного пользователя.

## Зачем нужна трассировка

### Чего не видно снаружи

Представим, что веб-сервер иногда отвечает за 200 мс вместо обычных
двух. `top` показывает, что процессор свободен, `iostat` (см. главу 17)
— что диск не загружен, в `/proc/<pid>/status` ничего необычного.
Все эти инструменты показывают **состояние** системы в момент опроса
или **накопленные счётчики**: сколько всего было переключений
контекста, сколько прочитано байт. Задержка в 200 мс, которая
случается раз в минуту, растворяется в среднем значении за секунду.

Чтобы её найти, нужно увидеть **конкретный** медленный запрос: в
какой момент поток заснул, в какой функции ядра, кто и когда его
разбудил. Это значит — записывать события по мере того, как они
происходят, с точным временем, номером CPU и задачи. Именно
это делает трассировка. Её родственник `strace` (см. главу 3)
показывает системные вызовы одного процесса (process), но останавливает
процесс на каждом вызове через `ptrace` и не видит, что происходит
внутри ядра между входом и выходом. Нам нужны механизмы, которые
работают внутри ядра, стоят микросекунды или наносекунды и могут
смотреть на всю систему сразу.

### Метрики, трассы и профили

Наблюдаемость обычно делят на три вида данных, и у каждого свой
механизм в ядре.

**Метрика** — число, которое растёт или меняется со временем: счётчик
прерываний в `/proc/interrupts`, `nr_switches`, байты в
`/proc/diskstats`. Метрики дешёвы (ядро просто увеличивает
переменную), но теряют детали: по счётчику не скажешь, какое из
десяти тысяч переключений было долгим.

**Трасса** (trace) — последовательность отдельных событий с временем
и контекстом: «в 1234.567890 на CPU 3 задача nginx-812 вошла в
`do_sys_openat2`». Трасса сохраняет всё, но стоит дороже и быстро
растёт: трассировщик function на нагруженной машине пишет миллионы
записей в секунду. Поэтому трассы пишут в кольцевой буфер в памяти,
фильтруют на входе и включают ненадолго.

**Профиль** (profile) — статистическая картина того, где проходит
время: «35% тактов процессора — в функции `copy_user_generic`».
Профиль строится **сэмплированием**: много раз в секунду
прерываем процессор и записываем, какая инструкция выполнялась.
Отдельные сэмплы не важны, важна их статистика; цена регулируется
частотой.

Граница между видами размыта, и это хорошо видно на eBPF: программа,
подключённая к точке трассировки, может не записывать событие, а
увеличить счётчик в map или положить длительность в гистограмму, то
есть превратить трассу в метрику прямо в ядре.

### Статическая и динамическая инструментация

Инструментация (instrumentation) — код, добавленный ради наблюдения.
Её можно добавить двумя способами.

**Статическая** инструментация вписана в исходники и попадает в
двоичный файл при сборке. В ядре это tracepoints — их около двух
тысяч, у каждой есть имя, описанный формат записи и стабильное
место в коде — и вызовы `__fentry__` в начале функций. Плюс
статических точек — они поставлены там, где автор подсистемы считал
важным, и снабжены осмысленными полями. Минус — только там.

**Динамическая** инструментация ставится в уже работающий код без
пересборки. Kprobe можно поставить почти на любую инструкцию ядра,
uprobe — на любую инструкцию любой программы. Платой за гибкость
становится нестабильность: имена и аргументы внутренних функций
меняются от версии к версии ядра, функция может быть встроена
(inlined) компилятором и вовсе исчезнуть как отдельная точка.

### Цена наблюдения

Механизмы, которые разбирает глава, проектировались под одно жёсткое
требование: **выключенная трассировка почти ничего не стоит**. Ядро
дистрибутива собрано со всеми tracepoints и с вызовом `__fentry__` в
каждой функции; если бы каждая точка стоила хотя бы условный
переход с чтением переменной из памяти, это заметно замедлило бы
систему. Поэтому выключенная точка — это инструкция NOP (пустая
операция) в машинном коде: процессор декодирует её и идёт дальше. При
включении NOP **переписывается** в вызов или переход прямо в
работающем ядре. Как переписать код, который в этот момент могут
выполнять другие CPU, — отдельная задача, и мы разберём её
решение.

Включённая трассировка стоит уже ощутимо. Запись события в
кольцевой буфер ftrace — порядка сотни наносекунд, срабатывание kprobe
через `int3` — около микросекунды (исключение (exception), переход в обработчик,
возврат), uprobe ещё дороже, потому что требует входа в ядро из user
space. Отсюда практическое правило главы: фильтровать как можно
раньше — по функции, по PID, по условию на поля события, — и
агрегировать в ядре, а не выгружать всё наружу.

### Кто имеет право наблюдать

Трассировка ядра видит чужие данные: аргументы системных вызовов
других пользователей, содержимое структур ядра, адреса ядра (что
ослабляет KASLR). Поэтому доступ к ней ограничен, и у каждой
подсистемы своя проверка.

- **tracefs** — обычная файловая система с правами доступа: каталог
  `/sys/kernel/tracing` по умолчанию доступен только root.
- **perf_events** проверяет sysctl `kernel.perf_event_paranoid` и
  capability `CAP_PERFMON` (до Linux 5.8 — только `CAP_SYS_ADMIN`).
- **eBPF** проверяет sysctl `kernel.unprivileged_bpf_disabled` и
  capability `CAP_BPF`; для программ трассировки дополнительно нужна
  `CAP_PERFMON`, для сетевых — `CAP_NET_ADMIN`.

Посмотрим на эти настройки в нашей системе:

```text
$ cat /proc/sys/kernel/perf_event_paranoid
4
$ cat /proc/sys/kernel/unprivileged_bpf_disabled
2
$ cat /proc/sys/kernel/kptr_restrict
1
```

Уровни `perf_event_paranoid` описаны прямо в исходниках:

```c
// linux: kernel/events/core.c
/*
 * perf event paranoia level:
 *  -1 - not paranoid at all
 *   0 - disallow raw tracepoint access for unpriv
 *   1 - disallow cpu events for unpriv
 *   2 - disallow kernel profiling for unpriv
 *   4 - disallow all unpriv perf event use
 */
#ifdef CONFIG_SECURITY_PERF_EVENTS_RESTRICT
int sysctl_perf_event_paranoid __read_mostly = PERF_SECURITY_MAX;
#else
int sysctl_perf_event_paranoid __read_mostly = 2;
#endif
```

- Уровень 2 — значение по умолчанию в upstream: непривилегированный
  пользователь может считать события **своих** процессов и только в
  user space (флаг `exclude_kernel`). Профилировать собственную
  программу можно, заглядывать в ядро — нет.
- Уровень 1 разрешает ещё и события ядра для своих процессов, 0 —
  события целого CPU (то есть всех задач на нём), −1 снимает
  ограничения.
- Уровень 4 (`PERF_SECURITY_MAX`) запрещает непривилегированным
  пользователям `perf_event_open()` вовсе. Его включает опция
  `CONFIG_SECURITY_PERF_EVENTS_RESTRICT`, и так собраны ядра Ubuntu и
  ряда других дистрибутивов. Проверка стоит в самом начале системного
  вызова: `if (perf_paranoid_any() && !perfmon_capable()) return
  -EACCES;`.

`unprivileged_bpf_disabled` = 2 означает, что непривилегированный
`bpf()` запрещён, но root может переключить значение в 0 (при 1
запрет необратим до перезагрузки). `kptr_restrict` = 1 заставляет
ядро печатать адреса ядра (`%pK`, в том числе в `/proc/kallsyms`)
нулями для тех, у кого нет `CAP_SYSLOG`. Кроме того, режим
**lockdown** (см. главу 22) в состоянии `confidentiality` запрещает
даже root читать память ядра через kprobes и eBPF.

Из-за этих ограничений большинство команд главы выполняются от root
(приглашение `#`). Там, где механизм можно показать без привилегий,
мы будем это делать: модель ftrace и модель uprobe в user space
работают от обычного пользователя.

## Как ядро готовится к трассировке

### `-pg`, `mcount` и `__fentry__`

Идея трассировки функций старше Linux. Компилятор GCC с флагом `-pg`
вставляет в начало каждой функции вызов служебной функции — исторически
она называлась `mcount`, — чтобы профилировщик `gprof` мог считать
вызовы. Ядро использует тот же флаг, но подставляет **свою** функцию.
Флаги собираются в главном `Makefile` ядра:

```make
/* linux: Makefile */
ifdef CONFIG_FUNCTION_TRACER
ifdef CONFIG_FTRACE_MCOUNT_USE_CC
  CC_FLAGS_FTRACE	+= -mrecord-mcount
...
ifdef CONFIG_HAVE_FENTRY
  # s390-linux-gnu-gcc did not support -mfentry until gcc-9.
  ifeq ($(call cc-option-yn, -mfentry),y)
    CC_FLAGS_FTRACE	+= -mfentry
    CC_FLAGS_USING	+= -DCC_USING_FENTRY
  endif
endif
export CC_FLAGS_FTRACE
KBUILD_CFLAGS	+= $(CC_FLAGS_FTRACE) $(CC_FLAGS_USING)
```

Здесь три флага, и каждый нужен.

- `-pg` (он добавляется выше, в `CC_FLAGS_FTRACE := -pg`) включает
  саму вставку вызова.
- `-mfentry` переносит вызов в **самое начало** функции, до пролога —
  до того, как функция сохранила регистры и выделила кадр стека.
  Старый `mcount` вызывался после пролога, и обработчику было трудно
  восстановить аргументы и адрес возврата. В точке `__fentry__` всё
  просто: аргументы ещё лежат в регистрах по ABI (`rdi`, `rsi`, …),
  на вершине стека — адрес возврата в саму функцию, а под ним — адрес
  возврата в вызывающую функцию.
- `-mrecord-mcount` заставляет компилятор записать **адрес каждого
  такого вызова** в отдельную секцию `__mcount_loc`. Без неё ядру
  пришлось бы искать вызовы `__fentry__` в машинном коде, а раньше это
  и делал отдельный скрипт `recordmcount`, разбиравший объектные
  файлы. В ядре Ubuntu 7.0 включён `CONFIG_FTRACE_MCOUNT_USE_CC=y`:
  таблицу строит сам GCC.

Посмотрим, что получается, на нашем примере
`examples/24-tracing/minift.c`, который собирается с теми же флагами,
что и ядро (`-pg -mfentry -mrecord-mcount`):

```text
$ cd examples/24-tracing && make
$ objdump -dr --no-show-raw-insn build/minift.o | awk '/<leaf>:/,/^$/'
00000000000005e0 <leaf>:
 5e0:	endbr64
 5e4:	call   5e9 <leaf+0x9>
			5e5: R_X86_64_PLT32	__fentry__-0x4
 5e9:	lea    0x1(%rdi,%rdi,2),%eax
 5ed:	ret
 5ee:	xchg   %ax,%ax
```

Функция `leaf()` вычисляет `x * 3 + 1` одной инструкцией `lea`, но
перед ней стоят ещё две. `endbr64` — маркер IBT (Indirect Branch
Tracking, часть Intel CET): на процессоре с включённым IBT косвенный
переход разрешён только на такую инструкцию, поэтому она открывает
каждую функцию, адрес которой может быть взят. Сразу за ней —
пятибайтовый `call` с relocation на `__fentry__`. Поэтому в ядре
с IBT точка трассировки находится не в начале функции, а по адресу
«начало функции + 4».

Адреса вызовов собраны в секции `__mcount_loc`:

```text
$ readelf -SW build/minift.o | grep mcount
  [ 7] __mcount_loc      PROGBITS        0000000000000000 00080c 000018 00   A  0   0  1
  [ 8] .rela__mcount_loc RELA            0000000000000000 006b30 000048 18   I 31   7  8
$ readelf -rW build/minift.o | grep -A4 rela__mcount_loc
Relocation section '.rela__mcount_loc' at offset 0x6b30 contains 3 entries:
    Offset             Info             Type               Symbol's Value  Symbol's Name + Addend
0000000000000000  0000000200000001 R_X86_64_64            0000000000000000 .text + 5e4
0000000000000008  0000000200000001 R_X86_64_64            0000000000000000 .text + 5f4
0000000000000010  0000000200000001 R_X86_64_64            0000000000000000 .text + 624
```

Секция размером 0x18 байт — три восьмибайтовых адреса, по одному на
каждую инструментированную функцию (`leaf`, `middle`, `work`). Сами
адреса пока нули, их заполнит компоновщик по relocations
`R_X86_64_64` (о relocations — глава 4): `.text + 0x5e4` — это
ровно адрес `call` в `leaf()`. Остальные функции файла помечены
атрибутом `no_instrument_function` — в ядре это макрос `notrace` — и
вызова `__fentry__` не получили. Так в ядре помечают сам код
трассировки: иначе обработчик трассировки вызывал бы сам себя.

При компоновке ядра секции `__mcount_loc` из всех объектных файлов
сливаются в одну таблицу между символами `__start_mcount_loc` и
`__stop_mcount_loc`:

```c
// linux: include/asm-generic/vmlinux.lds.h
#define MCOUNT_REC()	. = ALIGN(8);				\
			__start_mcount_loc = .;			\
			KEEP(*(__mcount_loc))			\
			KEEP_PATCHABLE				\
			__stop_mcount_loc = .;			\
```

`KEEP` запрещает компоновщику выбросить секцию как неиспользуемую.
В ядре дистрибутива в таблице несколько десятков тысяч адресов — по
одному на каждую функцию, которую можно трассировать.

### Таблица `__mcount_loc` и NOP

Если бы вызовы `__fentry__` оставались в коде, каждая функция ядра
тратила бы на них такт-другой: `__fentry__` в ядре — это просто
возврат. Поэтому на ранней стадии загрузки, в `start_kernel()`
(см. главу 2), ядро вызывает `ftrace_init()`:

```c
// linux: kernel/trace/ftrace.c
void __init ftrace_init(void)
{
	extern unsigned long __start_mcount_loc[];
	extern unsigned long __stop_mcount_loc[];
	unsigned long count, flags;
	int ret;
...
	count = __stop_mcount_loc - __start_mcount_loc;
	if (!count) {
		pr_info("ftrace: No functions to be traced?\n");
		goto failed;
	}

	ret = ftrace_process_locs(NULL,
				  __start_mcount_loc,
				  __stop_mcount_loc);
```

- `count` — число записей в таблице, то есть число функций, доступных
  для трассировки.
- `ftrace_process_locs()` сортирует адреса (таблицу самого ядра при
  `CONFIG_BUILDTIME_MCOUNT_SORT=y`, как в Ubuntu, сортирует ещё сборка,
  поэтому здесь сортируются только таблицы модулей), создаёт для каждого запись
  `struct dyn_ftrace` и вызывает `ftrace_update_code()`, которая
  превращает каждый вызов в NOP.

Запись о функции минимальна:

```c
// linux: include/linux/ftrace.h
struct dyn_ftrace {
	unsigned long		ip; /* address of mcount call-site */
	unsigned long		flags;
	struct dyn_arch_ftrace	arch;
};
```

`ip` — адрес инструкции `call`, `flags` — счётчик ссылок (сколько
трассировщиков хотят видеть эту функцию; младшие 19 бит) и флаги
состояния в старших битах: `FTRACE_FL_ENABLED` (вызов сейчас включён),
`FTRACE_FL_REGS` (обработчику нужен полный `pt_regs`),
`FTRACE_FL_TRAMP` (вызов ведёт в собственный trampoline одного
обработчика), `FTRACE_FL_DIRECT` (прямой вызов, его использует BPF
trampoline) и другие. Записи хранятся в страницах (page) памяти — структурах `ftrace_page`,
отсортированными по адресу, поэтому по адресу функции запись
находится двоичным поиском — так работает `ftrace_location()`.

Само превращение делает архитектурный код:

```c
// linux: arch/x86/kernel/ftrace.c
static const char *ftrace_nop_replace(void)
{
	return x86_nops[5];
}
...
static int ftrace_verify_code(unsigned long ip, const char *old_code)
{
	char cur_code[MCOUNT_INSN_SIZE];
...
	/* read the text we want to modify */
	if (copy_from_kernel_nofault(cur_code, (void *)ip, MCOUNT_INSN_SIZE)) {
		WARN_ON(1);
		return -EFAULT;
	}

	/* Make sure it is what we expect it to be */
	if (memcmp(cur_code, old_code, MCOUNT_INSN_SIZE) != 0) {
		ftrace_expected = old_code;
		WARN_ON(1);
		return -EINVAL;
	}

	return 0;
}
```

- `x86_nops[5]` — пятибайтовая «длинная» NOP `0f 1f 44 00 00`
  (`nopl 0x0(%rax,%rax,1)`). Одна инструкция, а не пять однобайтовых
  `nop`: процессор декодирует её за один раз, и, что важнее, другой
  CPU не может оказаться «посередине» последовательности, когда мы её
  поменяем.
- `ftrace_verify_code()` перед каждой правкой читает текущие байты и
  сравнивает с ожидаемыми. Если там не `call __fentry__` (или не NOP
  при обратной правке) — правки не будет, ftrace выключится с
  предупреждением. Ядро переписывает свой собственный код, и ошибка в
  адресе испортила бы произвольную инструкцию.
- `MCOUNT_INSN_SIZE` на x86 равен 5 — размер `call rel32`.

При загрузке модуля происходит то же самое для его секции
`__mcount_loc`: функции модуля сразу становятся NOP, но их записи
помечаются `FTRACE_FL_DISABLED`, пока код модуля не станет
read-only. Ядро пишет об этой работе в журнал:

```text
# dmesg | grep ftrace
[    0.087316] ftrace: allocating 58614 entries in 230 pages
[    0.087318] ftrace: allocated 230 pages with 6 groups
```

58 614 записей — столько функций ядра можно трассировать. Их список
— в файле `available_filter_functions` в tracefs.

### Правка работающего кода

При загрузке правка простая: работает один CPU, код никто не
выполняет, и `text_poke_early()` просто пишет новые байты. Когда же
трассировку включают на работающей системе, всё сложнее. Включить
функцию — значит заменить 5 байт `0f 1f 44 00 00` на
`e8 xx xx xx xx` (`call ftrace_caller`), а в этот момент другой CPU
может выполнять именно эту функцию. Процессор x86 не гарантирует, что
запись пяти байт будет атомарной для **выборки инструкций** другим
ядром: тот может прочитать половину старой инструкции и половину
новой и выполнить мусор. Остановить все процессоры
(`stop_machine()`) можно, но это дорого и плохо работает, когда
нужно править десятки тысяч мест.

Решение — точка останова как временная «заглушка». Его описывает
комментарий к `smp_text_poke_batch_finish()` (раньше она называлась
`text_poke_bp_batch()`):

```c
// linux: arch/x86/kernel/alternative.c
 * Modify multi-byte instructions by using INT3 breakpoints on SMP.
 * We completely avoid using stop_machine() here, and achieve the
 * synchronization using INT3 breakpoints and SMP cross-calls.
 *
 * The way it is done:
 *	- For each entry in the vector:
 *		- add an INT3 trap to the address that will be patched
 *	- SMP sync all CPUs
 *	- For each entry in the vector:
 *		- update all but the first byte of the patched range
 *	- SMP sync all CPUs
 *	- For each entry in the vector:
 *		- replace the first byte (INT3) by the first byte of the
 *		  replacing opcode
 *	- SMP sync all CPUs
```

Разберём три шага на примере одной функции.

1. **Первый байт заменяется на `int3` (`0xcc`).** Запись одного байта
   атомарна. Теперь любой CPU, который дойдёт до этого места, получит
   исключение (exception) #BP, и обработчик
   `smp_text_poke_int3_handler()` **эмулирует** новую инструкцию: для
   `call` он кладёт адрес возврата на стек и переходит на цель, для
   NOP — просто переходит за конец пятибайтового диапазона. Ни один
   CPU не выполнит частично изменённую инструкцию: он либо ещё
   выполняет старую целиком, либо попадает в `int3`.
2. **«Синхронизация всех CPU»** (`smp_text_poke_sync_each_cpu()`)
   рассылает межпроцессорное прерывание (IPI), выполнение которого
   сериализует конвейер каждого ядра: после неё ни у кого в конвейере
   не осталось старой копии инструкции.
3. **Байты со второго по пятый** переписываются на новые. Пока первый
   байт — `int3`, хвост инструкции никто не исполняет, и порядок записи
   не важен. Снова синхронизация.
4. **Первый байт** заменяется на первый байт новой инструкции (`0xe8`)
   — снова одна атомарная запись — и последняя синхронизация.

Пакетный вариант делает каждый шаг сразу для целого пакета адресов:
массив `text_poke_array` занимает одну страницу, это 256 записей
`smp_text_poke_loc` по 16 байт. Поэтому включение трассировщика
function для всех функций ядра — это несколько сотен пакетов по три
рассылки IPI на каждый, а не десятки тысяч остановок машины. Тем же механизмом пользуются static keys, static calls,
kprobes и livepatch.

### Static keys и jump labels

Tracepoint устроен иначе, чем вызов `__fentry__`: это не вызов в
начале функции, а условие посреди кода — «если к точке кто-то
подключён, записать событие». Обычный `if (enabled)` стоил бы чтения
переменной и условного перехода в каждой точке. **Static key**
(механизм также называют jump label) убирает и то, и другое:
условие закодировано **в самом машинном коде**.

```c
// linux: arch/x86/include/asm/jump_label.h
#define JUMP_TABLE_ENTRY(key, label)			\
	".pushsection __jump_table,  \"aw\" \n\t"	\
	_ASM_ALIGN "\n\t"				\
	ANNOTATE_DATA_SPECIAL "\n"			\
	".long 1b - . \n\t"				\
	".long " label " - . \n\t"			\
	_ASM_PTR " " key " - . \n\t"			\
	".popsection \n\t"

/* This macro is also expanded on the Rust side. */
#ifdef CONFIG_HAVE_JUMP_LABEL_HACK
#define ARCH_STATIC_BRANCH_ASM(key, label)		\
	"1: jmp " label " # objtool NOPs this \n\t"	\
	JUMP_TABLE_ENTRY(key " + 2", label)
...
static __always_inline bool arch_static_branch(struct static_key * const key, const bool branch)
{
	asm goto(ARCH_STATIC_BRANCH_ASM("%c0 + %c1", "%l[l_yes]")
		: :  "i" (key), "i" (branch) : : l_yes);
	return false;
l_yes:
	return true;
}
```

- `asm goto` — расширение GCC: ассемблерная вставка, которая может
  передать управление на метку C (`l_yes`). Компилятор знает, что из
  вставки есть два выхода, и раскладывает код так, что «холодная»
  ветка (`return true`, то есть запись события) уходит в конец
  функции, а «горячая» идёт прямо.
- В точке `1:` компилятор ставит `jmp l_yes`, а при сборке ядра
  утилита `objtool` заменяет этот переход на NOP подходящей длины — два
  или пять байт (это и есть `CONFIG_HAVE_JUMP_LABEL_HACK`). Так
  выключенная ветка стоит одну NOP.
- `JUMP_TABLE_ENTRY` кладёт в секцию `__jump_table` запись из трёх
  полей: смещение до инструкции (`1b - .`), смещение до метки
  перехода и смещение до самого `struct static_key`. Смещения
  относительные, чтобы таблица не требовала relocations при KASLR.
- Младшие биты адреса ключа (`+ 2`, `+ %c1`) хранят флаги: какой
  ветке соответствует NOP. Указатели на структуры выровнены, и
  младшие биты в них свободны.

Когда кто-то вызывает `static_branch_enable(&key)`, ядро проходит по
всем записям `__jump_table`, относящимся к этому ключу, и через тот же
`int3`-механизм превращает NOP в `jmp`. Посмотрим на настоящий код
tracepoint в модуле `tp_demo`, который мы соберём в разделе о
tracepoints:

```text
$ objdump -dr --no-show-raw-insn tp_demo.o | awk '/<tick>:/,/^$/'
0000000000000350 <tick>:
 350:	call   355 <tick+0x5>
			351: R_X86_64_PLT32	__fentry__-0x4
...
 374:	mov    %esi,0x0(%rip)        # 37a <tick+0x2a>
			376: R_X86_64_PC32	.bss+0x4
 37a:	xchg   %ax,%ax
 37c:	mov    0x0(%rip),%rsi        # 383 <tick+0x33>
			37f: R_X86_64_PC32	system_percpu_wq-0x4
...
 3b6:	mov    %gs:0x0(%rip),%eax        # 3bd <tick+0x6d>
			3b9: R_X86_64_PC32	cpu_number-0x4
...
 3d2:	mov    0x0(%rip),%rax        # 3d9 <tick+0x89>
			3d5: R_X86_64_PC32	__tracepoint_tp_demo_tick+0x34
...
 3f3:	call   3f8 <tick+0xa8>
			3f4: R_X86_64_PLT32	__SCT__tp_func_tp_demo_tick-0x4
```

По адресу `0x37a` стоит `xchg %ax,%ax` — двухбайтовая NOP (`66 90`).
Это и есть точка трассировки: функция идёт дальше, к
`schedule_delayed_work()`. Код записи события (`0x3b6` и дальше)
вынесен за `ret` функции, и попасть туда можно только тогда, когда
NOP станет `jmp 3b6`. Двухбайтовая форма выбрана потому, что цель
перехода близко (в пределах 127 байт). В начале функции тот же файл
показывает вызов `__fentry__` — его превратит в NOP ftrace при
загрузке модуля.

### Модель в user space: `minift`

Механизмы этого раздела удобно потрогать руками, не имея root. Наша
программа `minift.c` собрана с флагами ядра и делает с собой то же,
что ядро делает с собой при загрузке и при включении трассировки:
находит свои вызовы `__fentry__` по таблице `__mcount_loc`,
превращает их в NOP, затем включает выбранные функции, переписывая NOP
в `call ft_caller`, и записывает события в буфер.

Компоновщик сам определяет символы `__start___mcount_loc` и
`__stop___mcount_loc` для любой секции, имя которой — допустимый
идентификатор C. Правка кода — функция `patch()`:

```c
{{#include ../../examples/24-tracing/minift.c:nop}}
```

- `nop5` — те же байты, что `x86_nops[5]` в ядре.
- `make_call()` строит `call rel32`: смещение отсчитывается от конца
  пятибайтовой инструкции.
- `patch()` повторяет логику `ftrace_verify_code()`: сначала проверяет,
  что на месте лежат ожидаемые байты, и только потом пишет. Страница
  кода в user space отображена только на чтение и выполнение, поэтому
  на время записи мы делаем её доступной для записи через
  `mprotect()`. У нас один поток, и протокол с `int3` не нужен: никто
  не выполняет эту функцию, пока мы её правим.

Таблица обходится дважды — «при загрузке» и «при включении»:

```c
{{#include ../../examples/24-tracing/minift.c:update}}
```

`ft_init()` — аналог `ftrace_update_code()`: каждое место, где сейчас
`call __fentry__`, становится NOP. `ft_set()` — аналог
`ftrace_replace_code()`: для функций, имя которых подходит под
шаблон (как в файле `set_ftrace_filter`), NOP меняется на
`call ft_caller` и обратно.

Запустим программу и посмотрим на байты в начале `work()` на каждом
этапе:

```text
$ build/minift
compiled  work+0x4: e8 40 00 00 00  (call __fentry__)
mcount records: 3, converted to NOP: 3
boot      work+0x4: 0f 1f 44 00 00  (nop)
enabled: 3
enabled   work+0x4: e8 41 00 00 00  (call ft_caller)
disabled: 3
work(2) = 16, 7 events:
  work <-main
  middle <-work
  leaf <-middle
  leaf <-middle
  middle <-work
  leaf <-middle
  leaf <-middle
```

Три состояния одних и тех же пяти байт — ровно жизненный цикл точки
ftrace: после компиляции `call __fentry__`, после «загрузки» NOP,
после включения `call ft_caller`. Смещение вызова изменилось на 1,
потому что в `ft_tramp.S` функция `ft_caller` идёт сразу за
однобайтовой `__fentry__` (это `ret`). Вывод трассы — в формате
трассировщика function: «функция `<-` вызвавшая функция». Как
обработчик узнаёт обе, мы увидим в следующем разделе, когда дойдём до
`ftrace_caller`.

## tracefs и ftrace

### Файловая система tracefs

ftrace управляется не системными вызовами, а файлами. Для этого в ядре
есть отдельная файловая система **tracefs**; её точка монтирования —
`/sys/kernel/tracing`. Каждый файл в ней — объект ядра с
собственными `file_operations` (как в procfs и sysfs, см. главу 15):
запись строки в файл — команда, чтение — ответ. Раньше ftrace жил в
`debugfs` (`/sys/kernel/debug/tracing`), и для совместимости при
обращении к старому пути ядро автоматически монтирует tracefs и туда.
Если tracefs не смонтирован, это делает одна команда:

```text
# mount -t tracefs nodev /sys/kernel/tracing
# cd /sys/kernel/tracing
# ls
available_events            max_graph_depth        set_graph_notrace
available_filter_functions  options                snapshot
available_tracers           osnoise                stack_max_size
buffer_percent              per_cpu                stack_trace
buffer_size_kb              printk_formats         stack_trace_filter
buffer_total_size_kb        README                 synthetic_events
current_tracer              saved_cmdlines         timestamp_mode
dynamic_events              saved_cmdlines_size    touched_functions
dyn_ftrace_total_info       set_event              trace
enabled_functions           set_event_notrace_pid  trace_clock
error_log                   set_event_pid          trace_marker
events                      set_ftrace_filter      trace_marker_raw
free_buffer                 set_ftrace_notrace     trace_options
function_profile_enabled    set_ftrace_notrace_pid trace_pipe
hwlat_detector              set_ftrace_pid         trace_stat
instances                   set_graph_function     tracing_cpumask
kprobe_events               ...                    tracing_on
```

Файлов много, но групп немного.

- **Выбор трассировщика:** `available_tracers` (что собрано в ядро),
  `current_tracer` (что включено сейчас; `nop` — ничего).
- **Управление записью:** `tracing_on` (0 или 1 — писать ли в буфер),
  `buffer_size_kb` (размер буфера на один CPU), `trace_clock` (источник
  времени для меток).
- **Чтение:** `trace` (снимок буфера), `trace_pipe` (потребляющее
  чтение), `per_cpu/cpuN/` (то же для одного CPU, плюс двоичный
  `trace_pipe_raw`).
- **Фильтры трассировщиков функций:** `set_ftrace_filter`,
  `set_ftrace_notrace`, `set_ftrace_pid`, `set_graph_function`;
  список доступных функций — `available_filter_functions`, включённых
  сейчас — `enabled_functions`.
- **События:** каталог `events/` (tracepoints), `set_event`,
  `available_events`, а также `kprobe_events`, `uprobe_events`,
  `dynamic_events` для динамических событий.
- **Экземпляры:** каталог `instances/`, в котором можно создавать
  независимые копии всего этого набора со своим буфером.

Список трассировщиков в ядре Ubuntu 7.0:

```text
# cat available_tracers
timerlat osnoise hwlat blk mmiotrace function_graph wakeup_dl wakeup_rt wakeup function nop
```

Трассировщик (tracer) — это модуль ftrace, который сам решает, что и
когда писать в буфер. Главные из них — `function` и `function_graph`;
остальные (`wakeup*`, `hwlat`, `osnoise`, `timerlat`) измеряют
задержки и мы коротко разберём их в конце раздела. События
(tracepoints, kprobes) работают **при любом** трассировщике, включая
`nop`: это отдельный механизм, который пишет в тот же буфер.

### Трассировщик function

Включим трассировку функций ядра, ограничив её одной группой функций,
иначе буфер переполнится за доли секунды:

```text
# echo 'vfs_*' > set_ftrace_filter
# wc -l enabled_functions
0 enabled_functions
# echo function > current_tracer
# wc -l enabled_functions
71 enabled_functions
# cat /etc/hostname > /dev/null
# echo nop > current_tracer
# grep ' cat-' trace | head
             cat-48213   [002] .....  9512.381927: vfs_statx <-vfs_fstatat
             cat-48213   [002] .....  9512.381935: vfs_getattr_nosec <-vfs_statx
             cat-48213   [002] .....  9512.381955: vfs_fstat <-__do_sys_newfstat
             cat-48213   [002] .....  9512.381956: vfs_getattr_nosec <-vfs_fstat
             cat-48213   [002] .....  9512.382011: vfs_open <-path_openat
             cat-48213   [002] .....  9512.382019: vfs_fstat <-__do_sys_newfstat
             cat-48213   [002] .....  9512.382020: vfs_getattr_nosec <-vfs_fstat
             cat-48213   [002] .....  9512.382027: vfs_read <-ksys_read
             cat-48213   [002] .....  9512.382031: vfs_write <-ksys_write
             cat-48213   [002] .....  9512.382036: vfs_read <-ksys_read
```

Строка записи состоит из полей, которые описывает заголовок файла
`trace` (мы отрезали его `grep`): имя задачи и её pid (`cat-48213`),
номер CPU, пять флагов контекста (запрещены ли прерывания или
softirq, нужен ли resched, в каком контексте — hardirq, softirq или
обычном, — глубина запрета вытеснения, запрет миграции; точки значат
«нет»), время в секундах от загрузки, затем функция и через `<-` —
функция, из которой её вызвали. Мы видим путь `cat`: `vfs_open()` из
`path_openat()` при открытии файла (см. главу 14), `vfs_read()` из
`ksys_read()`, `vfs_write()` при записи в `/dev/null`.

Важен файл `enabled_functions`: пока трассировщик выключен,
файл пуст, после включения в нём 71 функция — те, что подошли под
шаблон `vfs_*`. Только в этих 71 местах NOP превратился в `call`; в
остальных десятках тысяч функций ядро по-прежнему выполняет NOP.

### От NOP до записи: `ftrace_caller` и `ftrace_ops`

Куда ведёт включённый `call`? В ассемблерный trampoline
`ftrace_caller`:

```c
/* linux: arch/x86/kernel/ftrace_64.S */
SYM_FUNC_START(ftrace_caller)
	ANNOTATE_NOENDBR
	/* save_mcount_regs fills in first two parameters */
	save_mcount_regs

	CALL_DEPTH_ACCOUNT

	/* Stack - skipping return address of ftrace_caller */
	leaq MCOUNT_REG_SIZE+8(%rsp), %rcx
	movq %rcx, RSP(%rsp)

SYM_INNER_LABEL(ftrace_caller_op_ptr, SYM_L_GLOBAL)
	ANNOTATE_NOENDBR
	/* Load the ftrace_ops into the 3rd parameter */
	movq function_trace_op(%rip), %rdx

	/* regs go into 4th parameter */
	leaq (%rsp), %rcx
...
SYM_INNER_LABEL(ftrace_call, SYM_L_GLOBAL)
	ANNOTATE_NOENDBR
	call ftrace_stub

	/* Handlers can change the RIP */
	movq RIP(%rsp), %rax
	movq %rax, MCOUNT_REG_SIZE(%rsp)

	restore_mcount_regs
```

1. `save_mcount_regs` сохраняет на стеке регистры, в которых
   трассируемая функция получила аргументы (`rdi`, `rsi`, `rdx`,
   `rcx`, `r8`, `r9`) и `rax`, а также готовит первые два аргумента
   обработчика: `rdi` = адрес точки вызова в трассируемой функции
   (адрес возврата из `ftrace_caller` минус 5), `rsi` = адрес возврата
   из трассируемой функции в **её** вызывающую — он лежит на стеке
   прямо над адресом возврата в функцию. Это и есть пара `ip`,
   `parent_ip`, которую печатает трассировщик function.
2. Третий аргумент — указатель на `struct ftrace_ops`, текущий
   «клиент» ftrace, четвёртый — сохранённые регистры (`ftrace_regs`).
3. `ftrace_call:` — инструкция `call ftrace_stub`, которая тоже
   **переписывается** при смене обработчика: функция
   `ftrace_update_ftrace_func()` подставляет на её место вызов
   нужного обработчика через `smp_text_poke_single()`.
4. После обработчика `RIP` из сохранённых регистров кладётся обратно
   на место адреса возврата: обработчик может **изменить**, куда
   вернётся управление. Этим пользуются livepatch (перенаправить
   вызов на исправленную функцию) и kprobes.

Наш `ft_tramp.S` делает то же самое в упрощённом виде: сохраняет
регистры аргументов, вычисляет `ip` (адрес возврата минус 5) и
`parent_ip` (следующее слово на стеке) и вызывает `ft_handler()`.

Обработчик описывает структура `ftrace_ops`:

```c
// linux: include/linux/ftrace.h
struct ftrace_ops {
	ftrace_func_t			func;
	struct ftrace_ops __rcu		*next;
	unsigned long			flags;
	void				*private;
	ftrace_func_t			saved_func;
#ifdef CONFIG_DYNAMIC_FTRACE
	struct ftrace_ops_hash		local_hash;
	struct ftrace_ops_hash		*func_hash;
	struct ftrace_ops_hash		old_hash;
	unsigned long			trampoline;
	unsigned long			trampoline_size;
```

- `func` — функция, которую нужно вызвать при входе в трассируемую
  функцию. Для трассировщика function это `function_trace_call()`,
  для kprobes на ftrace — `kprobe_ftrace_handler()`, для fprobe и
  function_graph — свои.
- `func_hash` — два хеша адресов: `filter_hash` (какие функции
  трассировать; пустой — все) и `notrace_hash` (какие исключить). Их
  содержимое и есть то, что мы пишем в `set_ftrace_filter` и
  `set_ftrace_notrace`.
- `trampoline` — собственный trampoline этого `ftrace_ops`. Если
  функцию трассирует ровно один клиент, ядро копирует код
  `ftrace_caller` в отдельный кусок памяти, вшивает в него вызов
  `func` и направляет `call` в начале функции прямо туда. Если
  клиентов несколько, `call` ведёт в общий trampoline, а оттуда — в
  `ftrace_ops_list_func()`, которая проходит по списку `next` и
  вызывает каждого, чей фильтр подходит:

```c
// linux: kernel/trace/ftrace.c
	do_for_each_ftrace_op(op, ftrace_ops_list) {
		/* Stub functions don't need to be called nor tested */
		if (op->flags & FTRACE_OPS_FL_STUB)
			continue;
...
		if ((!(op->flags & FTRACE_OPS_FL_RCU) || rcu_is_watching()) &&
		    ftrace_ops_test(op, ip, regs)) {
			if (FTRACE_WARN_ON(!op->func)) {
				pr_warn("op=%p %pS\n", op, op);
				goto out;
			}
			op->func(ip, parent_ip, op, fregs);
		}
	} while_for_each_ftrace_op(op);
```

`ftrace_ops_test()` проверяет `ip` по хешам фильтров данного
клиента. Так одна точка `__fentry__` обслуживает одновременно
трассировщик function, kprobe, BPF-программу и livepatch, и каждый
видит только свои функции. Флаг `FTRACE_OPS_FL_RCU` означает, что
обработчик пользуется RCU (см. главу 12) и не должен вызываться там,
где RCU не следит за CPU — например, в idle.

Обработчик трассировщика function короткий:

```c
// linux: kernel/trace/trace_functions.c
	if (unlikely(!tr->function_enabled))
		return;

	bit = ftrace_test_recursion_trylock(ip, parent_ip);
	if (bit < 0)
		return;

	parent_ip = function_get_true_parent_ip(parent_ip, fregs);

	trace_ctx = tracing_gen_ctx_dec();

	trace_function(tr, ip, parent_ip, trace_ctx, NULL);

	ftrace_test_recursion_unlock(bit);
```

- `ftrace_test_recursion_trylock()` — защита от рекурсии. Если
  обработчик (или функция, которую он вызывает) сам окажется
  трассируемым, второй вход в него на том же CPU и в том же контексте
  будет отброшен. Контекстов четыре — обычный, softirq, hardirq, NMI,
  — и для каждого свой бит в `current->trace_recursion`: прерывание
  посреди обработчика может трассироваться, повторный вход того же
  уровня — нет.
- `function_get_true_parent_ip()` — поправка на function_graph: если
  адрес возврата уже подменён на `return_to_handler` (об этом ниже),
  настоящий вызывающий берётся из теневого стека.
- `tracing_gen_ctx_dec()` собирает те самые пять флагов контекста
  (прерывания, preempt count и т. д.).
- `trace_function()` резервирует в кольцевом буфере запись типа
  `TRACE_FN`, кладёт в неё `ip` и `parent_ip` и фиксирует её. Имена
  функций в буфер не пишутся — только адреса; в имена их превращает
  чтение файла `trace` через kallsyms.

### Трассировщик function_graph

Трассировщик function видит только **вход** в функцию. Чтобы узнать
длительность, нужен ещё и **выход**, а инструментации на выходе
компилятор не вставляет. function_graph решает это подменой адреса
возврата: при входе в функцию обработчик запоминает настоящий адрес
возврата в отдельном стеке и кладёт на его место адрес своего
trampoline. Когда функция выполнит `ret`, она «вернётся» в
trampoline, тот запишет событие выхода и прыгнет по настоящему
адресу.

Подмена делается в `prepare_ftrace_return()`:

```c
// linux: arch/x86/kernel/ftrace.c
void prepare_ftrace_return(unsigned long ip, unsigned long *parent,
			   unsigned long frame_pointer)
{
	unsigned long return_hooker = (unsigned long)&return_to_handler;

	if (unlikely(skip_ftrace_return()))
		return;

	if (!function_graph_enter(*parent, ip, frame_pointer, parent))
		*parent = return_hooker;
}
```

- `parent` — **адрес ячейки стека**, где лежит адрес возврата
  трассируемой функции (а не сам адрес). Только имея указатель на
  ячейку, можно её переписать.
- `function_graph_enter()` кладёт запись в **теневой стек** задачи
  (`current->ret_stack`, по умолчанию 4096 байт на задачу, выделяется
  при первом включении function_graph для всех задач). Запись — это
  `struct ftrace_ret_stack` с полями `ret` (настоящий адрес возврата),
  `func` (адрес функции) и `retp` (где он лежал). Затем она вызывает
  `entry`-обработчики подписчиков; трассировщик function_graph пишет в
  буфер событие «вход в функцию» с глубиной вложенности.
- Если запись удалась, `*parent = return_hooker`: на стеке вместо
  адреса возврата теперь `return_to_handler`.

Trampoline выхода:

```c
/* linux: arch/x86/kernel/ftrace_64.S */
SYM_CODE_START(return_to_handler)
	UNWIND_HINT_UNDEFINED
	ANNOTATE_NOENDBR

	/* Store original rsp for pt_regs.sp value. */
	movq %rsp, %rdi

	/* Restore return_to_handler value that got eaten by previous ret instruction. */
	subq $8, %rsp
	UNWIND_HINT_FUNC

	/* Save ftrace_regs for function exit context  */
	subq $(FRAME_SIZE), %rsp

	movq %rax, RAX(%rsp)
	movq %rdx, RDX(%rsp)
	movq %rbp, RBP(%rsp)
	movq %rdi, RSP(%rsp)
	movq %rsp, %rdi

	call ftrace_return_to_handler

	movq %rax, %rdi
	movq RDX(%rsp), %rdx
	movq RAX(%rsp), %rax
```

- В момент входа функция уже выполнила `ret`, и в `rax`/`rdx` лежит
  её возвращаемое значение. Его нужно сохранить: обработчик выхода
  — обычная функция C, которая эти регистры испортит.
- `ftrace_return_to_handler()` снимает запись с теневого стека,
  вызывает `return`-обработчики (трассировщик записывает событие
  выхода с длительностью, а с опцией `funcgraph-retval` — и
  возвращаемое значение) и **возвращает настоящий адрес возврата**.
- Дальше (в цитате не показано) управление передаётся по этому адресу
  через последовательность `call`/`mov`/`ret`, а не через `jmp *%rdi`:
  косвенный переход требовал бы `endbr64` в точке назначения, которой
  в адресе возврата нет, а `ret` к тому же сохраняет баланс в стеке
  предсказания возвратов процессора.

В нашей модели то же самое делают `ft_handler()` и
`ft_graph_return()`:

```c
{{#include ../../examples/24-tracing/minift.c:handler}}
```

`parent_slot` — тот же указатель на ячейку стека, `ret_stack` — тот же
теневой стек. Запустим модель в режиме графа:

```text
$ build/minift -g
compiled  work+0x4: e8 40 00 00 00  (call __fentry__)
mcount records: 3, converted to NOP: 3
boot      work+0x4: 0f 1f 44 00 00  (nop)
enabled: 3
enabled   work+0x4: e8 41 00 00 00  (call ft_caller)
disabled: 3
work(2) = 16, 14 events:
              | work() {
              |   middle() {
    1.466 us  |     leaf(); /* = 1 */
    1.397 us  |     leaf(); /* = 4 */
    7.054 us  |   } /* middle = 5 */
              |   middle() {
    1.397 us  |     leaf(); /* = 4 */
    1.397 us  |     leaf(); /* = 7 */
    7.123 us  |   } /* middle = 11 */
   18.927 us  | } /* work = 16 */
```

Формат повторяет настоящий function_graph: функция без вложенных
вызовов печатается одной строкой `leaf();`, у остальных есть `{` и
`}` с длительностью на закрывающей строке. Длительности в модели
завышены — в них входит `clock_gettime()` и запись события, но
структура дерева и возвращаемые значения точные.

Настоящий function_graph на функции `do_sys_openat2()`:

```text
# echo do_sys_openat2 > set_graph_function
# echo function_graph > current_tracer
# echo 1 > options/funcgraph-retval
# cat /etc/hostname > /dev/null
# echo nop > current_tracer
# grep -A40 'do_sys_openat2() {' trace | head -34
 2)               |  do_sys_openat2() {
 2)               |    getname_flags() {
 2)   0.431 us    |      kmem_cache_alloc_noprof(); /* = 0xffff8f2e4b3e1000 */
 2)   0.390 us    |      __check_object_size(); /* = 0x0 */
 2)   1.693 us    |    } /* getname_flags = 0xffff8f2e4b3e1000 */
 2)               |    get_unused_fd_flags() {
 2)   0.381 us    |      alloc_fd(); /* = 0x3 */
 2)   0.792 us    |    } /* get_unused_fd_flags = 0x3 */
 2)               |    do_file_open() {
 2)               |      path_openat() {
 2)               |        alloc_empty_file() {
 2)   0.511 us    |          kmem_cache_alloc_noprof(); /* = 0xffff8f2e45a7d700 */
 2)   0.300 us    |          security_file_alloc(); /* = 0x0 */
 2)   1.583 us    |        } /* alloc_empty_file = 0xffff8f2e45a7d700 */
 2)   0.952 us    |        path_init(); /* = 0xffff8f2e40a1e030 */
 2)               |        link_path_walk() {
 2)   0.531 us    |          inode_permission(); /* = 0x0 */
 2)   0.461 us    |          walk_component(); /* = 0x0 */
 2)   1.894 us    |        } /* link_path_walk = 0x0 */
 2)               |        open_last_lookups() {
 2)   0.882 us    |          lookup_fast(); /* = 0xffff8f2e41d6a6c0 */
 2)   1.402 us    |        } /* open_last_lookups = 0x0 */
 2)               |        do_open() {
 2)   0.300 us    |          complete_walk(); /* = 0x0 */
 2)   0.401 us    |          may_open(); /* = 0x0 */
 2)               |          vfs_open() {
 2)   2.204 us    |            do_dentry_open(); /* = 0x0 */
 2)   2.645 us    |          } /* vfs_open = 0x0 */
 2)   3.957 us    |        } /* do_open = 0x0 */
 2) + 11.312 us   |      } /* path_openat = 0xffff8f2e4b2f0a00 */
 2) + 11.892 us   |    } /* do_file_open = 0xffff8f2e4b2f0a00 */
 2)   0.250 us    |    fd_install(); /* = 0xffff8f2e4b2f0a00 */
 2)   0.301 us    |    putname(); /* = 0x0 */
 2) + 16.394 us   |  } /* do_sys_openat2 = 0x3 */
```

`set_graph_function` ограничивает трассировку деревом под указанной
функцией: обработчик входа проверяет, не находимся ли мы внутри
`do_sys_openat2()`, и пропускает остальные. Здесь виден весь путь
`open()` из главы 14 — имя копируется из user space
(`getname_flags()`), выделяется номер file descriptor
(`get_unused_fd_flags()` вернул 3), path lookup
(`link_path_walk()`, `open_last_lookups()`), создание `struct file`
и `vfs_open()`, наконец `fd_install()` и освобождение имени
`putname()`. В исходниках 7.0 этих вызовов в теле `do_sys_openat2()`
не видно: их порождают макросы `CLASS(filename, …)` (получить имя
через `getname()`, освободить при выходе из области видимости) и
`FD_ADD()` (номер, открытие через `do_file_open()`, установка в
таблицу). Трасса показывает, во что они развернулись. Знак `+` перед длительностью
отмечает вызовы дольше 10 мкс (`!` — дольше 100 мкс, `#` — дольше
1 мс): так длинные участки сразу видны в большом выводе.

Цена function_graph выше, чем у function: на каждый вызов приходится
две записи в буфер и работа с теневым стеком. Кроме того, подмена
адресов возврата ломает раскрутку стека (stack unwinding), если она
не знает о `return_to_handler`; поэтому раскрутчики ядра (ORC,
frame pointer) спрашивают настоящий адрес у
`ftrace_graph_ret_addr()`.

### Фильтры и ограничения

Фильтры — главный инструмент против переполнения буфера. Файлы
фильтров принимают имена функций, шаблоны и команды:

```text
# echo 'tcp_*' > set_ftrace_filter            # replace the filter
# echo 'udp_*' >> set_ftrace_filter           # add to it
# echo '!tcp_poll' >> set_ftrace_filter       # remove one function
# echo ':mod:ext4' > set_ftrace_filter        # all functions of a module
# echo '*spin_lock*' > set_ftrace_notrace     # never trace these
# echo 48213 > set_ftrace_pid                 # only this task
# echo > set_ftrace_filter                    # empty: all functions
```

Каждая строка, записанная в `set_ftrace_filter`, разбирается
функцией `ftrace_match_records()`: шаблон сравнивается с именами
всех записей `dyn_ftrace` (имя ищется через kallsyms по `ip`), и
подходящие адреса попадают в `filter_hash` трассировщика. При
следующем включении только эти адреса станут `call`. Поэтому фильтр
не просто скрывает лишние записи при чтении — остальные функции даже
не вызывают обработчик.

`set_ftrace_pid` работает иначе: адресный фильтр от PID не зависит,
поэтому обработчик вызывается, но в начале проверяет флаг в
per-CPU данных трассировщика. Флаг обновляется при каждом context
switch (через tracepoint `sched_switch`): если на CPU пришла задача из
списка, трассировка на этом CPU включается. Опция
`options/function-fork` распространяет фильтр на потомков.

Трассировать можно не всё. Функции, помеченные `notrace`, и целые
файлы, собранные без `CC_FLAGS_FTRACE` (например, сам
`kernel/trace/`, ранний код загрузки, обработчики входа в ядро),
не имеют `__fentry__` и в `available_filter_functions` отсутствуют.
Не попадают туда и функции, полностью встроенные компилятором.

### Кольцевой буфер

Все трассировщики и все события ftrace пишут в один механизм —
кольцевой буфер (`kernel/trace/ring_buffer.c`). Требования к нему
жёсткие: писать в него могут из любого контекста, включая NMI и
обработчики прерываний; запись не должна брать блокировок (lock),
которые могли бы привести к взаимной блокировке с трассируемым
кодом; читатель не должен мешать писателю.

Решение — **отдельный буфер на каждый CPU**. Пишет в буфер CPU
только код, выполняющийся на этом CPU, и единственная гонка — когда
запись прерывается прерыванием, которое тоже пишет. Она решается
атомарными операциями над локальными счётчиками (`local_t`), без
блокировок. Буфер CPU — это кольцо из страниц:

```c
// linux: kernel/trace/ring_buffer.c
struct buffer_page {
	struct list_head list;		/* list of buffer pages */
	local_t		 write;		/* index for next write */
	unsigned	 read;		/* index for next read */
	local_t		 entries;	/* entries on this page */
	unsigned long	 real_end;	/* real end of data */
	unsigned	 order;		/* order of the page */
	u32		 id:30;		/* ID for external mapping */
	u32		 range:1;	/* Mapped via a range */
	struct buffer_data_page *page;	/* Actual data page */
};
```

- `list` связывает страницы в кольцо.
- `write` — смещение, с которого пойдёт следующая запись на этой
  странице. Резервирование места — атомарное прибавление к `write`
  (`local_add_return()`); если прерывание зарезервирует место между
  нашим чтением и записью, оно просто получит следующий кусок.
- `page` указывает на саму страницу данных `buffer_data_page`: в её
  начале — время первой записи (`time_stamp`) и `commit` — граница
  **зафиксированных** записей; дальше — сами события.

У буфера CPU четыре указателя на страницы: `tail_page` (куда пишут),
`commit_page` (до куда запись зафиксирована), `head_page` (самая
старая страница, откуда будут читать) и `reader_page` — отдельная
страница, которая **не входит в кольцо** и принадлежит читателю. Когда
читателю нужны новые данные, он атомарно (через `cmpxchg` на младших
битах указателя `list`) меняет свою пустую `reader_page` на
`head_page`: страница с данными выходит из кольца к читателю, пустая
встаёт на её место. Писатель и читатель никогда не работают с одной
страницей, а обмен — одна атомарная операция. Подробности —
`Documentation/trace/ring-buffer-design.rst`.

Каждое событие в буфере начинается с 32-битного заголовка:

```c
// linux: include/linux/ring_buffer.h
struct ring_buffer_event {
	u32		type_len:5, time_delta:27;

	u32		array[];
};
```

`type_len` — либо длина данных в 4-байтовых словах (до 28), либо
специальный тип: заполнитель в конце страницы, расширение времени,
абсолютная метка времени. `time_delta` — время от предыдущего
события на этой странице: 27 бит наносекунд хватает на ~134 мс, а
если пауза дольше, перед событием вставляется запись
`TIME_EXTEND`. Поэтому метка времени стоит 27 бит вместо 64.

Когда буфер полон, по умолчанию (`options/overwrite` = 1) самые
старые страницы перезаписываются: при трассировке нас обычно
интересует то, что случилось **последним**, перед проблемой. С
`overwrite` = 0 теряются новые события. Размер буфера задаётся на
CPU:

```text
# cat buffer_size_kb
1408
# echo 16384 > buffer_size_kb
# cat buffer_total_size_kb
98304
```

6 CPU по 16 МиБ — 96 МиБ памяти ядра. Число потерянных событий видно в
`per_cpu/cpuN/stats` (`overrun`, `dropped events`).

### Чтение буфера

Прочитать буфер можно тремя способами, и они различаются тем, что
происходит с данными.

- **`trace`** — неразрушающее чтение. Итератор проходит по буферам
  всех CPU, сливая события по времени, и ничего из буфера не
  удаляет; очистить его можно командой `echo > trace`. Запись при
  этом продолжается, поэтому на активной трассе часть страниц может
  быть перезаписана прямо во время чтения. До Linux 5.10 открытие
  `trace` останавливало запись; теперь это поведение включает опция
  `options/pause-on-trace` (по умолчанию 0), а для чтения «застывшей»
  картины удобнее сначала выполнить `echo 0 > tracing_on`.
- **`trace_pipe`** — потребляющее чтение, как из канала: прочитанные
  события удаляются, запись не останавливается, а если событий нет,
  `read()` блокируется. Это способ следить за трассой в реальном
  времени: `cat trace_pipe`.
- **`per_cpu/cpuN/trace_pipe_raw`** — двоичное потребляющее чтение
  целыми страницами буфера. Через него ядро отдаёт страницы
  без форматирования, а с `splice()` — даже без копирования. Это
  самый быстрый путь, и им пользуется trace-cmd.

Форматированием текста управляют файлы в `options/`:
`options/sym-offset` добавляет смещение внутри функции,
`options/record-tgid` — номер процесса (tgid) рядом с pid,
`options/stacktrace` — стек вызовов после каждого события.

### Экземпляры, `trace_marker`, задержки

Каталог `instances/` позволяет завести **независимый** набор
файлов со своим буфером: `mkdir instances/mytrace` создаёт полную
копию — `trace`, `events/`, `set_event`, `tracing_on`, свой
кольцевой буфер. Так разные инструменты могут трассировать
одновременно, не мешая друг другу (трассировщики функций, впрочем,
доступны в экземплярах с ограничениями). Удаляется экземпляр через
`rmdir`.

Программы в user space могут писать в буфер ftrace сами — через
файл `trace_marker`:

```text
# echo 'request 17 start' > trace_marker
# grep tracing_mark trace
            bash-1977    [001] .....  9601.230145: tracing_mark_write: request 17 start
```

Строка попадает в трассу рядом с событиями ядра, с тем же временем
и CPU. Это простой способ разметить трассу: «здесь программа начала
обработку запроса», и потом смотреть, что делало ядро между двумя
отметками. В ядре для той же цели есть `trace_printk()` — аналог
`printk()`, который пишет не в журнал, а в буфер ftrace; он
предназначен только для отладки, и ядро с ним печатает
предупреждение при загрузке.

Остальные трассировщики измеряют **задержки**. `irqsoff`,
`preemptoff` (если включены в конфигурации ядра) и `wakeup`,
`wakeup_rt`, `wakeup_dl` записывают самый длинный интервал, в течение
которого были запрещены прерывания или вытеснение, или прошло от
пробуждения задачи до её запуска. Максимум хранится в
`tracing_max_latency`, а трасса этого худшего случая — в буфере.
`hwlat` ищет паузы, вызванные железом (SMI, прерывания прошивки):
он крутит цикл с запрещёнными прерываниями и замечает разрывы во
времени. `osnoise` и `timerlat` измеряют «шум» операционной системы
— сколько времени у задачи отнимают прерывания, softirq и другие
потоки — и помогают настраивать системы реального времени; утилита
`rtla` (Real-Time Linux Analysis) из пакета `linux-tools` строит на
них отчёты. Трассировщик стека (`stack_trace`, включается через
sysctl `kernel.stack_tracer_enabled`) использует ftrace, чтобы при
входе в каждую функцию проверить глубину стека ядра, и хранит самый
глубокий стек.

## Tracepoints и события

### Точка трассировки в коде

Tracepoint — это вызов функции `trace_<имя>()` в исходниках ядра. Мы
уже встречали их в других главах: `trace_sched_process_fork` в
`copy_process()` (глава 5), `trace_signal_generate` при отправке
сигнала (глава 8), `block_rq_issue` на блочном уровне (глава 17).
Самая известная точка — в планировщике, в момент context switch:

```c
// linux: kernel/sched/core.c
		trace_sched_switch(preempt, prev, next, prev_state);
```

Вызов выглядит как обычная функция с аргументами, но это
inline-функция, сгенерированная макросами, и её тело почти пусто. На
каждую точку в ядре заведена структура:

```c
// linux: include/linux/tracepoint-defs.h
struct tracepoint {
	const char *name;		/* Tracepoint name */
	struct static_key_false key;
	struct static_call_key *static_call_key;
	void *static_call_tramp;
	void *iterator;
	void *probestub;
	struct tracepoint_func __rcu *funcs;
	struct tracepoint_ext *ext;
};
```

- `name` — имя точки, например `"sched_switch"`.
- `key` — static key, который включает точку (см. раздел о static
  keys выше). Пока он выключен, на месте точки в коде NOP.
- `funcs` — массив подключённых **probe**-функций (обработчиков)
  с их данными и приоритетами. Подключиться может кто угодно: ftrace
  (запись события в буфер), perf, eBPF, модуль ядра через
  `register_trace_sched_switch()`. Массив защищён RCU: обработчики
  добавляют, создавая новую копию массива, а старую освобождают
  после grace period.
- `static_call_key`, `static_call_tramp`, `iterator` — механизм
  static call, о котором ниже.

Важное отличие tracepoint от ftrace: tracepoint передаёт обработчику
**аргументы с типами** (`prev`, `next` — указатели на `task_struct`),
а не просто адрес функции. Поэтому точка годится для любого
потребителя и стабильна: её интерфейс — это прототип, а не
внутреннее устройство функции.

### Как устроен `trace_*()`

Тело `trace_<имя>()` генерирует макрос `__DECLARE_TRACE`:

```c
// linux: include/linux/tracepoint.h
#define __DECLARE_TRACE(name, proto, args, cond, data_proto)			\
	__DECLARE_TRACE_COMMON(name, PARAMS(proto), PARAMS(args), PARAMS(data_proto)) \
	static inline void __do_trace_##name(proto)			\
	{								\
		TRACEPOINT_CHECK(name)					\
		if (cond) {						\
			guard(srcu_fast_notrace)(&tracepoint_srcu);	\
			__DO_TRACE_CALL(name, TP_ARGS(args));		\
		}							\
	}								\
	static inline void trace_##name(proto)				\
	{								\
		if (static_branch_unlikely(&__tracepoint_##name.key))	\
			__do_trace_##name(args);			\
```

1. `static_branch_unlikely(&__tracepoint_##name.key)` — static key.
   Компилятор кладёт тело `__do_trace_*` в «холодную» ветку, а на
   месте условия — NOP. Именно эту двухбайтовую NOP мы видели в
   дизассемблере модуля `tp_demo`.
2. `cond` — дополнительное условие (у макроса `TRACE_EVENT_CONDITION`);
   у обычных точек это `1`.
3. `guard(srcu_fast_notrace)(&tracepoint_srcu)` — вход в критическую
   секцию SRCU (вариант RCU, допускающий более сложные контексты) до
   конца блока. Пока секция открыта, массив `funcs` не может быть
   освобождён. В дизассемблере это `incq %gs:(%r8)` — увеличение
   per-CPU счётчика читателей, без атомарных операций.
4. `__DO_TRACE_CALL` вызывает обработчики.

Вызов обработчиков устроен так:

```c
// linux: include/linux/tracepoint.h
#define __DO_TRACE_CALL(name, args)					\
	do {								\
		struct tracepoint_func *it_func_ptr;			\
		void *__data;						\
		it_func_ptr =						\
			rcu_dereference_raw((&__tracepoint_##name)->funcs); \
		if (it_func_ptr) {					\
			__data = (it_func_ptr)->data;			\
			static_call(tp_func_##name)(__data, args);	\
		}							\
	} while (0)
```

`static_call()` — **прямой** вызов через trampoline, адрес в котором
ядро переписывает тем же `int3`-механизмом. Если подключён один
обработчик, static call ведёт прямо в него; если несколько — в
функцию-итератор `__traceiter_<имя>()`, которая обходит массив
`funcs`. Косвенный вызов через указатель был бы проще, но с
retpoline-защитой от Spectre (см. главу 22) каждый косвенный вызов
дорог, а static call — обычный `call`. В дизассемблере `tick()` это
`call __SCT__tp_func_tp_demo_tick`.

Подключение обработчика делает `tracepoint_add_func()`:

```c
// linux: kernel/tracepoint.c
	switch (nr_func_state(tp_funcs)) {
	case TP_FUNC_1:		/* 0->1 */
		/*
		 * Make sure new static func never uses old data after a
		 * 1->0->1 transition sequence.
		 */
		tp_rcu_cond_sync(TP_TRANSITION_SYNC_1_0_1);
		/* Set static call to first function */
		tracepoint_update_call(tp, tp_funcs);
		/* Both iterator and static call handle NULL tp->funcs */
		rcu_assign_pointer(tp->funcs, tp_funcs);
		static_branch_enable(&tp->key);
		break;
```

Порядок важен. Сначала static call направляется на новый обработчик,
затем публикуется массив, и только **последним** включается static
key — точка начинает срабатывать, когда всё готово. При отключении
порядок обратный, а массив освобождается после grace period SRCU,
когда ни один CPU уже не может выполнять старый обработчик.

### Макрос `TRACE_EVENT`

Tracepoint сам по себе — только место вызова. Чтобы событие можно
было записать в буфер ftrace, прочитать в текстовом виде, отфильтровать
по полям и разобрать в perf, нужно описать **формат** записи. Это
делает макрос `TRACE_EVENT`. Вот описание `sched_switch`:

```c
// linux: include/trace/events/sched.h
TRACE_EVENT(sched_switch,

	TP_PROTO(bool preempt,
		 struct task_struct *prev,
		 struct task_struct *next,
		 unsigned int prev_state),

	TP_ARGS(preempt, prev, next, prev_state),

	TP_STRUCT__entry(
		__array(	char,	prev_comm,	TASK_COMM_LEN	)
		__field(	pid_t,	prev_pid			)
		__field(	int,	prev_prio			)
		__field(	long,	prev_state			)
		__array(	char,	next_comm,	TASK_COMM_LEN	)
		__field(	pid_t,	next_pid			)
		__field(	int,	next_prio			)
	),

	TP_fast_assign(
		memcpy(__entry->prev_comm, prev->comm, TASK_COMM_LEN);
		__entry->prev_pid	= prev->pid;
		__entry->prev_prio	= prev->prio;
		__entry->prev_state	= __trace_sched_switch_state(preempt, prev_state, prev);
		memcpy(__entry->next_comm, next->comm, TASK_COMM_LEN);
		__entry->next_pid	= next->pid;
		__entry->next_prio	= next->prio;
		/* XXX SCHED_DEADLINE */
	),
```

Четыре части макроса отвечают на четыре вопроса.

- `TP_PROTO` и `TP_ARGS` — прототип точки: что передаётся в
  `trace_sched_switch()`. Из них получается inline-функция, которую
  мы разобрали.
- `TP_STRUCT__entry` — **структура записи** в кольцевом буфере. Не
  указатели на `task_struct` (к моменту чтения задачи может уже не
  быть), а копии нужных полей: имена, PID, приоритеты, состояние.
  `__field` — скалярное поле, `__array` — массив фиксированной длины;
  есть ещё `__string` и `__dynamic_array` для данных переменной длины.
- `TP_fast_assign` — код, который заполняет запись из аргументов. Он
  выполняется только тогда, когда событие включено.
- `TP_printk` (в цитате не показан) — как печатать запись в файле
  `trace`; это строка формата и выражения над полями `__entry`.

Хитрость в том, что заголовок с `TRACE_EVENT` включается **много
раз** с разными определениями макроса. В обычном файле, который
только вызывает точку, `TRACE_EVENT` разворачивается в объявление
`trace_sched_switch()`. В одном файле с `#define CREATE_TRACE_POINTS`
заголовок через `include/trace/define_trace.h` включается снова и
снова, и каждый раз `TRACE_EVENT` значит другое — так называемые
стадии из каталога `include/trace/stages/`:

```text
$ ls .cache/linux-source-7.0.0/include/trace/stages/
init.h                   stage3_trace_output.h  stage6_event_callback.h
stage1_struct_define.h   stage4_event_fields.h  stage7_class_define.h
stage2_data_offsets.h    stage5_get_offsets.h
```

Первая стадия порождает определение `struct trace_event_raw_sched_switch`
из `TP_STRUCT__entry`, третья — функцию печати из `TP_printk`,
четвёртая — описание полей (то, что потом видно в файле `format`),
шестая — функцию `trace_event_raw_event_sched_switch()`, которая
резервирует место в буфере, выполняет `TP_fast_assign` и фиксирует
запись, седьмая — структуру `trace_event_call`, регистрирующую событие
в tracefs. Один макрос в одном месте описывает всё, и формат записи не
может разойтись с кодом печати.

### Событие в tracefs

Каждое событие — каталог `events/<система>/<событие>/`. Система —
это `TRACE_SYSTEM` из заголовка: `sched`, `irq`, `block`, `syscalls`
и т. д. Список всех событий — в `available_events`:

```text
# wc -l available_events
2589 available_events
# ls events/sched/sched_switch/
enable  filter  format  hist  hist_debug  id  inject  trigger
# cat events/sched/sched_switch/format
name: sched_switch
ID: 334
format:
	field:unsigned short common_type;	offset:0;	size:2;	signed:0;
	field:unsigned char common_flags;	offset:2;	size:1;	signed:0;
	field:unsigned char common_preempt_count;	offset:3;	size:1;	signed:0;
	field:int common_pid;	offset:4;	size:4;	signed:1;

	field:char prev_comm[16];	offset:8;	size:16;	signed:0;
	field:pid_t prev_pid;	offset:24;	size:4;	signed:1;
	field:int prev_prio;	offset:28;	size:4;	signed:1;
	field:long prev_state;	offset:32;	size:8;	signed:1;
	field:char next_comm[16];	offset:40;	size:16;	signed:0;
	field:pid_t next_pid;	offset:56;	size:4;	signed:1;
	field:int next_prio;	offset:60;	size:4;	signed:1;

print fmt: "prev_comm=%s prev_pid=%d prev_prio=%d prev_state=%s%s ==> next_comm=%s next_pid=%d next_prio=%d", ...
```

Файл `format` — это точное двоичное описание записи в буфере. Первые
8 байт у всех событий общие (`struct trace_entry`): номер типа
события (`common_type` = `ID`), флаги контекста, preempt count и PID.
Дальше — поля из `TP_STRUCT__entry` со смещениями и размерами. По
этому описанию trace-cmd и perf разбирают двоичные страницы буфера,
не зная заранее устройства событий конкретного ядра.

Включим событие и посмотрим на context switch:

```text
# echo 1 > events/sched/sched_switch/enable
# head -14 trace
# tracer: nop
#
# entries-in-buffer/entries-written: 5124/5124   #P:6
#
#                                _-----=> irqs-off/BH-disabled
#                               / _----=> need-resched
#                              | / _---=> hardirq/softirq
#                              || / _--=> preempt-depth
#                              ||| / _-=> migrate-disable
#                              |||| /     delay
#           TASK-PID     CPU#  |||||  TIMESTAMP  FUNCTION
#              | |         |   |||||     |         |
          <idle>-0       [003] d..2.  9711.032518: sched_switch: prev_comm=swapper/3 prev_pid=0 prev_prio=120 prev_state=R ==> next_comm=kworker/3:1 next_pid=211 next_prio=120
     kworker/3:1-211     [003] d..2.  9711.032527: sched_switch: prev_comm=kworker/3:1 prev_pid=211 prev_prio=120 prev_state=I ==> next_comm=swapper/3 next_pid=0 next_prio=120
# echo 0 > events/sched/sched_switch/enable
```

Трассировщик — `nop`: события пишут в буфер сами. Флаги `d..2.`
означают: прерывания запрещены (`d`), preempt count равен 2 —
точка вызывается из `__schedule()` под блокировкой runqueue.
`prev_state=I` — задача kworker ушла в состояние idle (`TASK_IDLE`,
см. главу 5).

Включать можно и целую систему (`events/sched/enable`), и все события
сразу (`events/enable`), и через один файл `set_event`:
`echo 'sched:sched_wakeup' >> set_event`.

### Фильтры, triggers и гистограммы

Каждое событие можно **отфильтровать** выражением над его полями:

```text
# echo 'prev_state & 2 && prev_comm ~ "postgres*"' > events/sched/sched_switch/filter
```

Выражение компилируется ядром (`kernel/trace/trace_events_filter.c`)
в список предикатов и проверяется **после** заполнения записи, но до
её фиксации: не подошедшая запись отбрасывается и в буфере не
остаётся. Здесь мы оставляем только переключения, при которых процесс
с именем `postgres…` ушёл спать в состояние D (`TASK_UNINTERRUPTIBLE`
= 2) — то есть ждёт ввода-вывода или блокировку.

**Triggers** — действия, которые выполняются при срабатывании
события: `stacktrace` (записать стек), `snapshot` (сохранить копию
буфера), `traceon`/`traceoff` (включить или остановить запись),
`enable_event`/`disable_event` (включить другое событие) и самое
мощное — `hist`, гистограмма. Триггер `hist` агрегирует события в
хеш-таблице прямо в ядре:

```text
# echo 'hist:keys=common_pid.execname:vals=bytes_req:sort=bytes_req.descending' > \
       events/kmem/kmalloc/trigger
# sleep 5
# head -12 events/kmem/kmalloc/hist
# event histogram
#
# trigger info: hist:keys=common_pid.execname:vals=hitcount,bytes_req:sort=bytes_req.descending:size=2048 [active]
#

{ common_pid: Xorg            [      1423] } hitcount:       1876  bytes_req:     924352
{ common_pid: firefox         [      3511] } hitcount:       4312  bytes_req:     611840
{ common_pid: systemd-journal [       402] } hitcount:        301  bytes_req:     289280
{ common_pid: sshd            [      2207] } hitcount:        212  bytes_req:      51968
{ common_pid: kworker/u12:2   [      8019] } hitcount:        633  bytes_req:      40512
{ common_pid: bash            [      1977] } hitcount:         97  bytes_req:      12416
```

Ключ — PID (с модификатором `.execname` он печатается вместе с именем),
значения — число событий и сумма поля `bytes_req`. Ничего не
записывается в кольцевой буфер: на каждое событие обновляется одна
строка хеш-таблицы. Это тот же переход от трассы к метрике в ядре,
о котором мы говорили в начале главы. На гистограммах строятся
**synthetic events** — составные события, например «длительность от
`sched_wakeup` до `sched_switch` для данного PID», — и утилиты вроде
`rtla`.

### События системных вызовов и raw tracepoints

Системные вызовы — особая группа событий `syscalls:sys_enter_*` и
`syscalls:sys_exit_*`. Их формат строится не из `TRACE_EVENT`, а из
метаданных, которые создаёт макрос `SYSCALL_DEFINE` (см. главу 3):
имена и типы аргументов каждого вызова. А срабатывают они от двух
общих точек `raw_syscalls:sys_enter` и `raw_syscalls:sys_exit`,
вызываемых на пути входа и выхода из системного вызова при флаге
задачи `SYSCALL_WORK_SYSCALL_TRACEPOINT`. В ядре 7.0 события входа умеют
копировать в запись строки и буферы из user space — например, имя
файла у `openat`:

```text
# echo 1 > events/syscalls/sys_enter_openat/enable
# cat /etc/hostname > /dev/null
# grep ' cat-' trace | tail -1
             cat-48530   [004] .....  9802.417321: sys_openat(dfd: 18446744073709551516, filename: 140727605784608 "/etc/hostname", flags: O_RDONLY)
```

`dfd` — это `AT_FDCWD` (−100), напечатанный как беззнаковое число, а
после адреса строки — её содержимое, прочитанное из памяти процесса.
Чтение памяти user space может вызвать page fault, поэтому такие
точки объявлены через `__DECLARE_TRACE_SYSCALL`: в них допустим сон,
и вместо SRCU используется вариант RCU для задач (`rcu_tasks_trace`).

**Raw tracepoint** — подключение к tracepoint **без** `TRACE_EVENT`:
обработчик получает сырые аргументы (указатели на `task_struct` и
т. п.), без копирования в запись. Так к точкам подключается eBPF
(программы типа `raw_tp` и `tp_btf`), для чего в секции
`__bpf_raw_tp_map` каждой точки лежит её описание. Бывают и точки
**без** событий: их объявляют `DECLARE_TRACE` без формата, в tracefs
они не видны, но доступны eBPF и модулям.

### Динамические события

Через tracefs можно не только включать существующие события, но и
создавать новые:

- `kprobe_events` — kprobe на функции или инструкции ядра;
- `uprobe_events` — uprobe в программе;
- `dynamic_events` — общий файл для всех видов, включая **fprobe**
  (`f:` — вход и выход функции через ftrace) и **eprobe** (`e:` —
  событие поверх существующего, с другим набором полей).

Синтаксис одинаков: тип, имя, место и **fetch-аргументы** — откуда
взять значения для полей записи:

```text
# echo 'p:myopen do_sys_openat2 dfd=$arg1:s32 path=+0($arg2):ustring' >> kprobe_events
# echo 'r:myopen_ret do_sys_openat2 ret=$retval' >> kprobe_events
# echo 'f:myvfs vfs_read file count' >> dynamic_events
# ls events/kprobes/ events/fprobes/
events/fprobes/:
enable  filter  myvfs

events/kprobes/:
enable  filter  myopen  myopen_ret
# echo 1 > events/kprobes/enable
# cat trace_pipe
             cat-48911   [001] ..... 10012.538114: myopen: (do_sys_openat2+0x0/0xd0) dfd=-100 path="/etc/hostname"
             cat-48911   [001] ..... 10012.538139: myopen_ret: (__x64_sys_openat+0x55/0xa0 <- do_sys_openat2) ret=3
^C
```

- `p:` ставит kprobe, `r:` — kretprobe (на возврат), `f:` — fprobe.
- `$arg1`, `$arg2` — аргументы функции по ABI (регистры `rdi`,
  `rsi`, …); суффикс `:s32` задаёт тип поля (без него регистр
  печатается как `x64`, и −100 выглядело бы как
  `0xffffffffffffff9c`); `+0($arg2)` — адрес по смещению 0,
  `:ustring` — строка, которую по этому адресу нужно читать из
  памяти user space. У `$retval` тип ядро само берёт из BTF:
  `do_sys_openat2()` возвращает `int`, поэтому `ret=3`. Для fprobe с BTF (см. раздел о eBPF) можно писать
  просто имена аргументов: `file count`.
- Новое событие ведёт себя как любое другое: у него есть `format`,
  `filter`, `trigger`, его видит perf.

Как kprobe попадает в код функции, мы разберём в отдельном разделе.

### Свой tracepoint в модуле

Модуль `tp_demo` из каталога примеров объявляет собственное событие.
Заголовок с описанием:

```c
{{#include ../../examples/24-tracing/tp_demo_trace.h:event}}
```

Это обычный `TRACE_EVENT`: аргументы — номер срабатывания и сколько
jiffies (см. главу 19) прошло с прошлого раза, запись — те же два
поля. Обёртка вокруг (в листинге не показана) — стандартная: защита
от повторного включения, которая **отключается** при
`TRACE_HEADER_MULTI_READ`, и в конце — `#include
<trace/define_trace.h>` с `TRACE_INCLUDE_PATH .`, чтобы стадии нашли
заголовок в каталоге модуля (для этого в `Makefile` стоит
`CFLAGS_tp_demo.o := -I$(src)`).

Модуль вызывает точку раз в секунду из delayed work (см. главу 18):

```c
{{#include ../../examples/24-tracing/tp_demo.c:fire}}
```

Перед включением заголовка в `tp_demo.c` стоит `#define
CREATE_TRACE_POINTS`: этот файл получает код всех стадий. Соберём
модуль (`make` в каталоге примеров собирает и модули) и загрузим его:

```text
# insmod tp_demo.ko
# ls /sys/kernel/tracing/events/tp_demo/
enable  filter  tp_demo_tick
# cd /sys/kernel/tracing
# echo 1 > events/tp_demo/tp_demo_tick/enable
# sleep 3; cat trace_pipe
     kworker/2:0-48102   [002] ..... 10233.104822: tp_demo_tick: count=27 delta=1024
     kworker/0:2-47715   [000] ..... 10234.128719: tp_demo_tick: count=28 delta=1024
     kworker/3:2-48207   [003] ..... 10235.152843: tp_demo_tick: count=29 delta=1024
^C
# echo 0 > events/tp_demo/tp_demo_tick/enable
# rmmod tp_demo
```

Счётчик уже 27: точка срабатывала с момента загрузки, но, пока
событие было выключено, на её месте стояла NOP, и записи не
создавались. Модуль просит срабатывать через `HZ` jiffies, то есть
через 1000 (так собрано ядро Ubuntu), а `delta` равна 1024 — это
работа таймерного колеса (см. главу 19): срок в 1000 jiffies попадает
на уровень колеса с шагом 64 jiffies и округляется вверх до 1024. События приходят с разных CPU: delayed work
ставится в per-CPU очередь `system_percpu_wq` и выполняется на том
CPU, где сработал его таймер (timer).

## trace-cmd

### Запись и отчёт

Работать с tracefs через `echo` и `cat` можно, но неудобно: нужно
помнить порядок команд, вовремя выключать трассировку, сохранять
результат. **trace-cmd** — утилита от автора ftrace, которая делает
это за нас, а главное — сохраняет трассу в двоичный файл `trace.dat`,
который можно разобрать потом и на другой машине. Мы уже встречали
её в главе 21, а события блочного уровня из главы 17 — те самые
tracepoints, которые она умеет записывать; теперь посмотрим, что она
делает.

```text
# trace-cmd record -p function_graph -g do_sys_openat2 -e sched:sched_switch \
      -F cat /etc/hostname
  plugin 'function_graph'
myhost
CPU0 data recorded at offset=0x1d4000
    0 bytes in size (0 uncompressed)
CPU1 data recorded at offset=0x1d5000
    4096 bytes in size (8192 uncompressed)
CPU2 data recorded at offset=0x1d6000
    4096 bytes in size (12288 uncompressed)
...
# trace-cmd report | head -8
cpus=6
             cat-49102 [002] 10511.211340: funcgraph_entry:                   |  do_sys_openat2() {
             cat-49102 [002] 10511.211342: funcgraph_entry:                   |    getname_flags() {
             cat-49102 [002] 10511.211342: funcgraph_entry:        0.411 us   |      kmem_cache_alloc_noprof();
             cat-49102 [002] 10511.211343: funcgraph_entry:        0.371 us   |      __check_object_size();
             cat-49102 [002] 10511.211343: funcgraph_exit:         1.623 us   |    }
             cat-49102 [002] 10511.211344: funcgraph_entry:                   |    get_unused_fd_flags() {
             cat-49102 [002] 10511.211344: funcgraph_entry:        0.351 us   |      alloc_fd();
```

Опции `record` прямо соответствуют файлам tracefs: `-p` — запись в
`current_tracer`, `-g` — в `set_graph_function`, `-l` — в
`set_ftrace_filter`, `-e` — включение события, `-f` — фильтр
события. `-F` запускает команду и трассирует только её: trace-cmd
пишет PID в `set_ftrace_pid` и `set_event_pid` и ставит опции,
распространяющие фильтр на потомков. В отчёте у каждой записи есть
имя события ftrace (`funcgraph_entry`, `funcgraph_exit`) — внутри
буфера записи трассировщиков функций тоже события, со своим
форматом в `events/ftrace/`.

### Как trace-cmd читает буфер

`trace-cmd record` делает следующее.

1. Настраивает tracefs: трассировщик, фильтры, события, размер
   буфера; очищает буфер.
2. Запускает **по процессу-читателю на каждый CPU**. Каждый
   открывает `per_cpu/cpuN/trace_pipe_raw` и через `splice()`
   переливает страницы кольцевого буфера во временный файл. Страница
   буфера передаётся целиком, без разбора и почти без копирования:
   `splice()` перемещает страницы между файлами через канал внутри
   ядра.
3. Включает `tracing_on` и запускает команду (или ждёт `Ctrl-C`).
4. По окончании выключает запись, дочитывает буферы и собирает
   `trace.dat`: заголовок, файлы `format` **всех** включённых событий,
   содержимое `/proc/kallsyms` (для имён функций), `printk_formats`
   (строки формата `trace_printk()`), `saved_cmdlines` (имена задач по
   PID) и затем страницы буферов всех CPU. Начиная с версии 7 файла
   секции могут сжиматься.
5. Возвращает tracefs в исходное состояние.

`trace-cmd report` читает `trace.dat` и делает то же, что ядро при
чтении файла `trace`: сливает страницы CPU по времени, разбирает
записи по описаниям из `format` и печатает. Поскольку форматы лежат в
файле, отчёт можно построить на машине с другим ядром. Тот же файл
открывает графическая программа KernelShark, а библиотеки
`libtraceevent` и `libtracefs`, на которых построен trace-cmd,
используют и другие инструменты, в том числе perf.

Из других команд полезны `trace-cmd list -e 'sched:*'` (список
событий), `trace-cmd stat` (что сейчас настроено в tracefs),
`trace-cmd stream` (печать в реальном времени без файла),
`trace-cmd reset` (выключить всё и вернуть размеры буферов) и
`trace-cmd record --max-graph-depth 3` для ограничения глубины
function_graph.

## perf_events

### Системный вызов `perf_event_open()`

Подсистема perf_events (`kernel/events/`) появилась в Linux 2.6.31 как
интерфейс к аппаратным счётчикам производительности и быстро стала
общим механизмом для любых «событий» — аппаратных, программных,
tracepoints, kprobes, uprobes. В отличие от ftrace, у неё нет файлов
управления: всё делает один системный вызов.

```c
int perf_event_open(struct perf_event_attr *attr, pid_t pid, int cpu,
                    int group_fd, unsigned long flags);
```

У него нет обёртки в glibc, его вызывают через `syscall()`. Вызов
создаёт **событие** (`struct perf_event` в ядре) и возвращает file
descriptor на него. Аргументы задают, что считать и где.

- `attr` — описание события: тип (`type`) и номер внутри типа
  (`config`), режим (считать или сэмплировать), что класть в сэмпл,
  исключения (`exclude_kernel`, `exclude_user`, `exclude_hv`),
  начальное состояние (`disabled`), наследование потомками
  (`inherit`).
- `pid` и `cpu` задают **область**. `pid` = 0, `cpu` = −1 — «эта
  задача на любом CPU»: событие включается, когда задача выполняется,
  и выключается при context switch. `pid` = −1, `cpu` = 3 — «всё, что
  выполняется на CPU 3», то есть все задачи; это требует более
  низкого `perf_event_paranoid` или `CAP_PERFMON`.
- `group_fd` объединяет события в **группу**: события группы всегда
  планируются на PMU вместе и читаются одним `read()`. Без групп
  отношение двух счётчиков (например, инструкций к тактам) было бы
  неточным: их могли бы считать в разные интервалы времени.

Начало обработчика — проверки прав, которые мы уже обсуждали:

```c
// linux: kernel/events/core.c
	if (perf_paranoid_any() && !perfmon_capable())
		return -EACCES;

	err = perf_copy_attr(attr_uptr, &attr);
	if (err)
		return err;

	/* Do we allow access to perf_event_open(2) ? */
	err = security_perf_event_open(PERF_SECURITY_OPEN);
	if (err)
		return err;

	if (!attr.exclude_kernel || attr.text_poke ||
	    ((attr.sample_type & PERF_SAMPLE_CALLCHAIN) &&
	     !attr.exclude_callchain_kernel)) {
		err = perf_allow_kernel();
		if (err)
			return err;
	}
```

- `perf_paranoid_any()` — уровень 4: непривилегированным запрещено
  всё.
- `perf_copy_attr()` копирует `perf_event_attr` из user space с учётом
  поля `size`: структура растёт от версии к версии, и старые
  программы передают меньший размер.
- `security_perf_event_open()` — хук LSM (см. главу 22): SELinux или
  BPF LSM могут запретить вызов независимо от sysctl.
- Если событие должно видеть режим ядра (`exclude_kernel` = 0) или
  записывать стек ядра, нужна проверка `perf_allow_kernel()`:
  `perf_event_paranoid` ≤ 1 или `CAP_PERFMON`. Поэтому программа
  обычного пользователя при уровне 2 должна ставить
  `exclude_kernel = 1`, а `perf` в таком случае сам добавляет к
  событиям модификатор `:u`.

Дальше вызов находит PMU по типу события, создаёт `perf_event`,
вызывает `pmu->event_init()`, привязывает событие к **контексту** —
задачи (`task_struct->perf_event_ctxp`) или CPU — и создаёт файл
`[perf_event]` с `file_operations` для `read()`, `ioctl()`, `mmap()`
и `poll()`.

### Типы событий и PMU

Каждый источник событий в perf — это **PMU** в широком смысле:
`struct pmu` с набором операций. Аппаратный блок счётчиков
процессора — один из них, но есть и программные. Все
зарегистрированные PMU видны в sysfs:

```text
$ ls /sys/bus/event_source/devices/
amd_iommu_0  breakpoint  cpu  ibs_fetch  ibs_op  kprobe  msr  power  power_core
software  tracepoint  uprobe
$ cat /sys/bus/event_source/devices/{cpu,software,tracepoint,kprobe,uprobe}/type
4
1
2
8
9
```

Число в `type` и есть значение `attr.type`. Фиксированные номера
описаны в `<linux/perf_event.h>`: `PERF_TYPE_HARDWARE` (0) — обобщённые
аппаратные события вроде «такты» и «инструкции», которые ядро само
переводит в коды конкретного процессора; `PERF_TYPE_SOFTWARE` (1) —
события, которые считает ядро; `PERF_TYPE_TRACEPOINT` (2) — любой
tracepoint, `config` = ID из его файла `format`; `PERF_TYPE_HW_CACHE`
(3); `PERF_TYPE_RAW` (4) — сырой код события процессора;
`PERF_TYPE_BREAKPOINT` (5) — аппаратные точки останова на данные.
Остальные номера выдаются динамически: на нашей машине `cpu` — 4 (то
же, что RAW), `kprobe` — 8, `uprobe` — 9, а `ibs_op` и `ibs_fetch` —
специальные PMU процессоров AMD для точного сэмплирования инструкций.

PMU описывает, как переводить имена событий в `config`:

```text
$ cd /sys/bus/event_source/devices/cpu
$ cat events/instructions events/cpu-cycles events/cache-misses
event=0xc0
event=0x76
event=0x64,umask=0x09
$ cat format/event format/umask
config:0-7,32-35
config:8-15
```

На этом процессоре (AMD Ryzen, архитектура Zen 2) «инструкции» —
событие процессора с кодом 0xc0 (retired instructions), «такты» —
0x76, «промахи кэша» — 0x64 с маской 0x09. Файлы `format` говорят, в
какие биты `config` класть код и маску. Так `perf` понимает и
запись `cpu/event=0xc0/`, и любое событие из документации
производителя.

Программные события (`software`) не требуют железа: их считает само
ядро в нужных местах вызовом `perf_sw_event()`. Например, обработчик
page fault (см. главу 9) на x86:

```c
// linux: arch/x86/mm/fault.c
	perf_sw_event(PERF_COUNT_SW_PAGE_FAULTS, 1, regs, address);
```

Так же считаются context switch, миграции между CPU, малые и большие
page fault. Особое программное событие `cpu-clock` (и `task-clock`)
— это hrtimer (см. главу 19), который тикает с заданным периодом. Им
сэмплируют там, где аппаратного PMU нет, например в виртуальных
машинах.

Интерфейс PMU для ядра:

```c
// linux: include/linux/perf_event.h
	int  (*add)			(struct perf_event *event, int flags);
	void (*del)			(struct perf_event *event, int flags);
...
	void (*start)			(struct perf_event *event, int flags);
	void (*stop)			(struct perf_event *event, int flags);
...
	void (*read)			(struct perf_event *event);
```

- `add()` — занять под событие аппаратный ресурс (свободный счётчик
  нужного типа) на текущем CPU; `del()` — освободить. Их вызывает ядро
  при context switch, когда событие задачи приходит на CPU и уходит с
  него.
- `start()` и `stop()` запускают и останавливают уже занятый счётчик;
  `stop()` с флагом `PERF_EF_UPDATE` заодно накапливает его значение.
- `read()` обновляет `event->count` текущим значением счётчика.

### Аппаратные счётчики

Счётчик PMU — это пара регистров MSR (model-specific register): в
**регистре выбора** события записаны код события, маска и флаги
(считать ли в режиме ядра, в user space, генерировать ли прерывание
при переполнении), в **регистре счётчика** — 48-битное значение,
которое процессор увеличивает при каждом событии. У Zen 2 шесть
универсальных счётчиков на ядро, у современных Intel — четыре или
восемь универсальных плюс три фиксированных (инструкции, такты, такты
опорной частоты). Счётчики ядра процессора принадлежат одному CPU,
поэтому при context switch ядро должно сохранить значения счётчиков
уходящей задачи и загрузить счётчики приходящей — это делают
`del()` и `add()`.

Считать можно в двух режимах.

- **Подсчёт (counting).** Счётчик просто накапливает значение;
  `read()` на file descriptor отдаёт сумму. Так работает `perf
  stat`. Цена близка к нулю: процессор считает сам, ядро только
  переключает счётчики при context switch.
- **Сэмплирование (sampling).** Счётчик заранее устанавливается в
  −N; через N событий он переполняется и вызывает прерывание
  переполнения — PMI (performance monitoring interrupt). Обработчик
  записывает сэмпл и снова ставит −N. Так работает `perf record`.

Посмотрим на подсчёт. При уровне 4, как в Ubuntu по умолчанию, обычный
пользователь не может открыть ни одного события, поэтому для этого
и следующих примеров с приглашением `$` уровень сначала понижаем до
upstream-значения 2:

```text
# sysctl kernel.perf_event_paranoid=2
kernel.perf_event_paranoid = 2
$ perf stat -e cycles,instructions,cache-misses,page-faults build/target
sum = 30

 Performance counter stats for 'build/target':

           412,615      cycles:u
           163,247      instructions:u                   #    0.40  insn per cycle
             4,112      cache-misses:u
                53      page-faults:u

       0.000913425 seconds time elapsed

       0.000000000 seconds user
       0.000875000 seconds sys
```

Суффикс `:u` добавил сам `perf`: при `perf_event_paranoid` = 2
события ядра обычному пользователю недоступны. 163 тысячи инструкций
на программу, которая вызывает `step()` пять раз, — это работа
динамического загрузчика, `printf()` и glibc. 53 page fault — первые
обращения к страницам программы и библиотек.

### Счётчики своими руками: `perfcount`

Программа `perfcount.c` делает то же, что `perf stat`, напрямую
через `perf_event_open()`. Открытие события:

```c
{{#include ../../examples/24-tracing/perfcount.c:open}}
```

- `disabled` ставится только лидеру группы: включение и выключение
  лидера (`ioctl` с `PERF_IOC_FLAG_GROUP`) управляет всей группой.
- `exclude_kernel` = 1 — считать только user space; это позволяет
  работать при `perf_event_paranoid` = 2.
- `read_format` с `PERF_FORMAT_GROUP` — один `read()` на лидере
  возвращает значения всех событий группы, а `TOTAL_TIME_ENABLED` и
  `TOTAL_TIME_RUNNING` — сколько времени группа была включена и
  сколько реально стояла на счётчиках (об этом в следующем
  подразделе).

Программа создаёт две группы — аппаратную (такты, инструкции,
промахи кэша) и программную (`task-clock`, page faults) — и измеряет
три участка: заполнение массива 64 МиБ, последовательное и случайное
суммирование:

```c
{{#include ../../examples/24-tracing/perfcount.c:measure}}
```

`PERF_EVENT_IOC_RESET` обнуляет счётчики, `ENABLE`/`DISABLE` включают
их ровно вокруг измеряемой функции. Структура, которую возвращает
`read()`, — `nr`, два времени и `nr` значений подряд.

```text
$ build/perfcount
fill (first touch) (result 0):
          68412774  cycles
          20971586  instructions
             33270  cache-misses
          29514821  task-clock (ns)
             16384  page-faults
  IPC 0.31, hw group ran 100% of the time
sequential (result 140737479966720):
          16873402  cycles
          41943112  instructions
           1048912  cache-misses
           4512346  task-clock (ns)
                 0  page-faults
  IPC 2.49, hw group ran 100% of the time
random (result 140737479966720):
         893214522  cycles
         100663395  instructions
          14982231  cache-misses
         227811044  task-clock (ns)
                 0  page-faults
  IPC 0.11, hw group ran 100% of the time
```

Разберём, что видно.

- **Заполнение**: 16 384 page fault — ровно по одному на каждую
  страницу 4 КиБ из 64 МиБ: память, выделенная `malloc()` через
  `mmap()`, получает физические страницы при первой записи (см.
  главу 9). `task-clock` (29,5 мс) намного больше, чем `cycles`
  (68 млн тактов — около 18 мс): такты мы считаем только в user space,
  а время обработки page fault в ядре в них не входит, в `task-clock`
  — входит.
- **Последовательное суммирование**: 42 млн инструкций — компилятор
  векторизовал цикл (по 4 элемента за итерацию, 10 инструкций на
  итерацию), IPC 2,5. Миллион промахов — по одному на 64-байтовую
  строку кэша из 64 МиБ: данные всё равно идут из памяти, но
  аппаратная предвыборка (prefetch) прячет задержку.
- **Случайное**: инструкций в 2,4 раза больше (без векторизации), а
  тактов — в 53 раза. 15 млн промахов почти на 16 млн обращений: каждое
  обращение идёт в DRAM, и процессор простаивает. IPC 0,11 — девять
  тактов из десяти конвейер ждёт память.

Это и есть ценность аппаратных счётчиков: время работы скажет только
«медленно», а отношение инструкций к тактам и число промахов —
«почему».

### Мультиплексирование

Что будет, если открыть больше событий, чем счётчиков в PMU? perf не
откажет, а будет **делить время**: по таймеру (раз в
`perf_event_mux_interval_ms`) ядро вызывает `perf_rotate_context()`,
которая снимает с PMU одну группу и ставит другую. Каждое событие
считает только часть времени, и это видно по двум временам из
`read_format`: `time_enabled` — сколько событие было включено,
`time_running` — сколько реально считало. `perf stat` масштабирует
значение: `count × time_enabled / time_running` — и показывает
процент в скобках:

```text
$ cat /sys/bus/event_source/devices/cpu/perf_event_mux_interval_ms
1
```

Интервал ротации — 1 мс (`PERF_CPU_HRTIMER` = 1000 / HZ). Масштабирование
предполагает, что нагрузка равномерна; для коротких всплесков оно
врёт. Поэтому связанные события объединяют в группу: группа целиком
либо стоит на PMU, либо нет, и отношения внутри группы точны.
Последняя строка вывода `perfcount` — «hw group ran 100% of the time»
— подтверждает, что наша группа из трёх событий поместилась на
счётчики целиком. Один из счётчиков может быть занят NMI watchdog
ядра (`kernel.nmi_watchdog`), который использует событие тактов для
обнаружения зависаний.

### Сэмплирование и переполнение

Сэмплирование включается полем `sample_period` (каждое N-е событие)
или `sample_freq` с флагом `freq` (N событий в секунду; ядро само
подбирает период по ходу работы). При переполнении счётчика PMU
посылает прерывание через локальный APIC (см. главу 18), и на x86
это **NMI** — немаскируемое прерывание: сэмпл можно получить даже
внутри кода, который запретил обычные прерывания, иначе такой код
был бы невидим для профилировщика. Обработчик:

```c
// linux: arch/x86/events/core.c
	for_each_set_bit(idx, x86_pmu.cntr_mask, X86_PMC_IDX_MAX) {
		if (!test_bit(idx, cpuc->active_mask))
			continue;

		event = cpuc->events[idx];
		last_period = event->hw.last_period;

		val = static_call(x86_pmu_update)(event);
		if (val & (1ULL << (x86_pmu.cntval_bits - 1)))
			continue;

		/*
		 * event overflow
		 */
		handled++;

		if (!static_call(x86_pmu_set_period)(event))
			continue;

		perf_sample_data_init(&data, 0, last_period);

		perf_sample_save_brstack(&data, event, &cpuc->lbr_stack, NULL);

		perf_event_overflow(event, &data, regs);
	}
```

- Цикл проходит по всем активным счётчикам этого CPU: NMI одно на
  всех, и нужно понять, какой счётчик переполнился.
- `x86_pmu_update()` читает счётчик и прибавляет прирост к
  `event->count`. Счётчик стартовал с −N; если старший бит значения
  (бит 47 при 48-битных счётчиках) ещё установлен, число всё ещё
  отрицательное — переполнения не было.
- `x86_pmu_set_period()` снова записывает −N (с поправкой на уже
  прошедшие события).
- `perf_event_overflow()` проверяет ограничения частоты (если
  обработка NMI занимает слишком много времени, ядро снижает
  `perf_event_max_sample_rate` и пишет об этом в журнал) и вызывает
  `perf_event_output()`, которая собирает сэмпл по `sample_type` —
  `regs->ip` как адрес инструкции, PID и TID, время, стек вызовов — и
  пишет его в кольцевой буфер события.

Адрес в сэмпле — это `regs->ip` в момент NMI, а не адрес
инструкции, которая вызвала переполнение: между ними проходит
несколько тактов (skid), и сэмпл «съезжает» на соседние инструкции.
Точные механизмы — PEBS у Intel и IBS у AMD (наши PMU `ibs_op`,
`ibs_fetch`) — записывают точный адрес аппаратно; в perf их включает
модификатор `:p`/`:pp`.

### Кольцевой буфер perf

Сэмплы передаются в user space через память, общую с ядром. Программа
вызывает `mmap()` на file descriptor события, и ядро отображает
1 + 2ⁿ страниц: первая — управляющая структура
`perf_event_mmap_page`, остальные — кольцевой буфер данных.

```c
// linux: include/uapi/linux/perf_event.h
	/*
	 * Control data for the mmap() data buffer.
	 *
	 * User-space reading the @data_head value should issue an smp_rmb(),
	 * after reading this value.
	 *
	 * When the mapping is PROT_WRITE the @data_tail value should be
	 * written by user-space to reflect the last read data, after issuing
	 * an smp_mb() to separate the data read from the ->data_tail store.
	 * In this case the kernel will not over-write unread data.
	 *
	 * See perf_output_put_handle() for the data ordering.
	 *
	 * data_{offset,size} indicate the location and size of the perf record
	 * buffer within the mmapped area.
	 */
	__u64   data_head;		/* head in the data section */
	__u64	data_tail;		/* user-space written tail */
	__u64	data_offset;		/* where the buffer starts */
	__u64	data_size;		/* data buffer size */
```

Протокол — классический кольцевой буфер с одним писателем и одним
читателем.

- Ядро пишет записи и сдвигает `data_head` (счётчик байт, растущий
  неограниченно; позиция в буфере — `head % size`).
- Читатель читает от `data_tail` до `data_head` и записывает новый
  `data_tail`. Барьеры памяти (см. главу 12) обязательны: прочитать
  `data_head` нужно **до** чтения данных (acquire), а записать
  `data_tail` — **после** (release), иначе процессор может переставить
  операции и читатель увидит недописанную запись или ядро затрёт
  непрочитанную.
- Если буфер отображён на запись (`PROT_WRITE`), ядро не перезаписывает
  непрочитанное: при переполнении оно теряет новые сэмплы и потом
  вставляет запись `PERF_RECORD_LOST` с их числом.

Каждая запись начинается с заголовка `perf_event_header` (тип,
флаги, размер). Типы — `PERF_RECORD_SAMPLE` (сэмпл),
`PERF_RECORD_MMAP2` (процесс отобразил файл — нужно, чтобы потом
превратить адрес в функцию), `PERF_RECORD_COMM`, `PERF_RECORD_FORK`,
`PERF_RECORD_EXIT`, `PERF_RECORD_LOST` и другие.

Программа `perfsample.c` — маленький `perf record` + `perf report`.
Событие сэмплирования:

```c
{{#include ../../examples/24-tracing/perfsample.c:attr}}
```

1000 сэмплов в секунду по тактам процессора, в сэмпле — `ip`, PID и
TID; если аппаратного PMU нет (`ENOENT`), программа переключается на
программный таймер `cpu-clock`. Чтение буфера:

```c
{{#include ../../examples/24-tracing/perfsample.c:mmap}}
```

Запись может «переломиться» через конец буфера, и тогда её приходится
собирать из двух кусков. Адрес из каждого сэмпла программа
превращает в имя функции через `dladdr()` (поэтому она собрана с
`-rdynamic`) и считает, сколько сэмплов попало в каждую. Функция
`hot()` выполняет тот же цикл, что `cold()`, но втрое дольше:

```text
$ build/perfsample
event: cycles, 812 samples, 0 lost records, 19488 bytes in buffer
   74.88%  hot
   24.88%  cold
    0.25%  main
```

Соотношение 3:1 восстановлено по 812 сэмплам за 0,8 секунды; каждая
запись занимает 24 байта (заголовок 8, `ip` 8, PID и TID по 4).
Два сэмпла попали в `main()` — на инструкции вокруг вызовов.

### `perf record` и `perf report`

Настоящий `perf record` делает то же самое в масштабе: открывает
событие на каждом CPU (или для каждой задачи), отображает буферы,
вычитывает их и пишет в файл `perf.data`. Кроме сэмплов, он
записывает `PERF_RECORD_MMAP2` для всех отображений файлов: по ним
`perf report` найдёт, к какому ELF-файлу (см. главу 4) и какой функции
относится адрес. Запишем профиль сжатия файла вместе со стеками
вызовов:

```text
# perf record -F 999 -g -- gzip -9 -k -f /tmp/linux.tar
[ perf record: Woken up 3 times to write data ]
[ perf record: Captured and wrote 0.952 MB perf.data (5873 samples) ]
# perf report --stdio --no-children --sort comm,dso,symbol | grep -v '^$' | head -24
# Samples: 5K of event 'cycles:P'
# Event count (approx.): 22743961052
#
# Overhead  Command  Shared Object      Symbol
# ........  .......  .................  ..................................
#
    61.08%  gzip     gzip               [.] longest_match
            |
            ---longest_match
               deflate
               zip
               treat_file
               main
               __libc_start_call_main
    19.77%  gzip     gzip               [.] deflate
    10.32%  gzip     gzip               [.] fill_window
     3.91%  gzip     gzip               [.] updcrc
     1.63%  gzip     [kernel.kallsyms]  [k] rep_movs_alternative
     0.88%  gzip     [kernel.kallsyms]  [k] clear_page_erms
     0.47%  gzip     gzip               [.] send_bits
     0.31%  gzip     [kernel.kallsyms]  [k] filemap_get_read_batch
```

`[.]` — функция user space, `[k]` — ядра. Почти всё время gzip
проводит в поиске совпадений `longest_match()`; из ядра заметны
копирование данных в user space при `read()` (`rep_movs_alternative`)
и обнуление новых страниц. Модификатор `:P` у события `cycles` значит,
что perf сам выбрал максимальную доступную точность (на AMD — через
IBS).

### Стеки вызовов

Ветка под `longest_match` — стек вызовов (call graph), записанный в
каждом сэмпле. Получить его в обработчике NMI не так просто, и у perf
три способа.

- **Frame pointer** (`-g` или `--call-graph fp`). Если программа
  собрана с `-fno-omit-frame-pointer`, регистр `rbp` в каждой функции
  указывает на сохранённый `rbp` вызывающей функции, а рядом лежит
  адрес возврата. Ядро проходит эту цепочку прямо в NMI
  (`perf_callchain_user()`), читая стек user space без page fault.
  Дёшево, но требует frame pointer; многие дистрибутивы (Fedora,
  Ubuntu с 24.04) снова собирают пакеты с ними именно ради
  профилирования. Стек ядра ядро раскручивает своим раскрутчиком ORC.
- **DWARF** (`--call-graph dwarf`). Ядро копирует в сэмпл кусок стека
  user space (по умолчанию 8 КиБ) и регистры, а `perf report` потом
  раскручивает его по отладочной информации `.eh_frame`. Работает без
  frame pointer, но сэмплы огромные.
- **LBR** (`--call-graph lbr`, Intel) — аппаратный журнал последних
  переходов процессора. Точный и дешёвый, но короткий (16–32
  вызова).

В последних версиях ядра (в 7.0 она уже есть) появилась ещё одна
возможность — **отложенная** раскрутка
стека user space (`kernel/unwind/deferred.c`). Проблема способа с
frame pointer в том, что в NMI нельзя обработать page fault: если
нужная страница стека user space не в памяти, цепочка обрывается.
С флагом `defer_callchain` в `perf_event_attr` обработчик NMI пишет
в сэмпл только стек ядра и «куки» — номер запроса, а раскрутку user
space откладывает на момент перед возвратом задачи в user space
(через `task_work`), где page fault уже допустим. Результат приходит
отдельной записью `PERF_RECORD_CALLCHAIN_DEFERRED` с тем же
cookie, и `perf report` склеивает её со всеми сэмплами, снятыми, пока
задача оставалась в ядре. Пока задача в ядре, её стек user space не
меняется, поэтому одна раскрутка годится для всех таких сэмплов.

Помимо `record`/`report`, у perf есть `perf top` (профиль в реальном
времени), `perf trace` (аналог strace на tracepoints системных
вызовов — без остановки процесса), `perf sched` (анализ событий
планировщика), `perf probe` (создание kprobe и uprobe по имени
функции и даже строке исходника — через `kprobe_events` и
`uprobe_events`) и `perf script` (вывод сырых событий для своих
скриптов).

## kprobes

### Точка останова в ядре

Tracepoints есть не везде, а `__fentry__` — только в начале функций.
Чтобы посмотреть на произвольное место ядра — середину функции,
значение регистра после конкретной инструкции, — нужна динамическая
инструментация. **Kprobe** — механизм, который ставит обработчик на
**любую** инструкцию ядра (кроме запрещённых, о них ниже). Им
пользуются `kprobe_events`, `perf probe`, eBPF-программы типа kprobe
и модули.

Kprobe описывает структура:

```c
// linux: include/linux/kprobes.h
struct kprobe {
	struct hlist_node hlist;

	/* list of kprobes for multi-handler support */
	struct list_head list;

	/*count the number of times this probe was temporarily disarmed */
	unsigned long nmissed;

	/* location of the probe point */
	kprobe_opcode_t *addr;

	/* Allow user to indicate symbol name of the probe point */
	const char *symbol_name;

	/* Offset into the symbol */
	unsigned int offset;

	/* Called before addr is executed. */
	kprobe_pre_handler_t pre_handler;

	/* Called after addr is executed, unless... */
	kprobe_post_handler_t post_handler;

	/* Saved opcode (which has been replaced with breakpoint) */
	kprobe_opcode_t opcode;

	/* copy of the original instruction */
	struct arch_specific_insn ainsn;
```

- `addr` — адрес инструкции; его можно задать напрямую или через
  `symbol_name` + `offset`, и тогда ядро найдёт адрес по kallsyms.
- `pre_handler` вызывается **до** выполнения инструкции, с
  регистрами процессора (`struct pt_regs`) в момент попадания в точку;
  `post_handler` — после.
- `opcode` — первый байт инструкции, который будет заменён на `int3`.
- `ainsn` — архитектурная часть: копия инструкции в специальном
  исполняемом слоте и сведения о том, как её выполнять.
- `hlist` — kprobes хранятся в хеш-таблице по адресу: обработчик
  `int3` должен быстро найти kprobe по `regs->ip`.

Регистрация (`register_kprobe()`) проверяет, что адрес можно
трассировать, копирует инструкцию в слот (`arch_prepare_kprobe()`) и
«взводит» точку:

```c
// linux: arch/x86/kernel/kprobes/core.c
void arch_arm_kprobe(struct kprobe *p)
{
	u8 int3 = INT3_INSN_OPCODE;

	text_poke(p->addr, &int3, 1);
	smp_text_poke_sync_each_cpu();
	perf_event_text_poke(p->addr, &p->opcode, 1, &int3, 1);
}
```

Одна запись одного байта — атомарна, поэтому никакого трёхшагового
протокола не нужно: `text_poke()` пишет `0xcc` через временное
отображение страницы (код ядра защищён от записи), затем
синхронизация всех CPU. `perf_event_text_poke()` сообщает о правке
кода perf: декодеры аппаратной трассировки (Intel PT) должны знать,
что инструкция изменилась.

### Срабатывание kprobe

Когда процессор доходит до `0xcc`, происходит исключение #BP. Ядро
вызывает цепочку обработчиков, и kprobes — один из первых:

```c
// linux: arch/x86/kernel/kprobes/core.c
int kprobe_int3_handler(struct pt_regs *regs)
{
	kprobe_opcode_t *addr;
	struct kprobe *p;
	struct kprobe_ctlblk *kcb;

	if (user_mode(regs))
		return 0;

	addr = (kprobe_opcode_t *)(regs->ip - sizeof(kprobe_opcode_t));
...
	kcb = get_kprobe_ctlblk();
	p = get_kprobe(addr);

	if (p) {
		if (kprobe_running()) {
			if (reenter_kprobe(p, regs, kcb))
				return 1;
		} else {
			set_current_kprobe(p, regs, kcb);
			kcb->kprobe_status = KPROBE_HIT_ACTIVE;
...
			if (!p->pre_handler || !p->pre_handler(p, regs))
				setup_singlestep(p, regs, kcb, 0);
			else
				reset_current_kprobe();
			return 1;
		}
```

1. `user_mode(regs)` — `int3` в user space kprobes не касается (это
   работа uprobes или отладчика).
2. Ловушка #BP — trap: сохранённый `regs->ip` указывает **за**
   `int3`, поэтому адрес точки — `ip - 1`.
3. `get_kprobe()` ищет kprobe в хеш-таблице. Если её нет, `int3`
   поставил кто-то другой (например, механизм правки кода), и
   обработчик возвращает 0.
4. `kprobe_running()` — уже выполняется другой kprobe на этом CPU:
   обработчик kprobe попал в другую kprobe. Это повторный вход;
   `reenter_kprobe()` просто выполнит инструкцию без обработчика и
   увеличит `nmissed`.
5. Иначе вызывается `pre_handler`. Если он вернул ненулевое значение,
   значит, он сам изменил `regs->ip` (например, чтобы перенаправить
   выполнение), и вытесненную инструкцию выполнять не нужно.
6. Иначе `setup_singlestep()` организует выполнение вытесненной
   инструкции.

Шестой шаг — самый тонкий. Первый байт инструкции заменён на `int3`;
вернуть его на место, выполнить и снова поставить `int3` нельзя: в
это время другой CPU мог бы пройти мимо точки. Поэтому
`arch_prepare_kprobe()` заранее копирует инструкцию в **слот** —
кусок исполняемой памяти ядра (`get_insn_slot()`) — и дописывает
после неё ещё один `int3`. Выполнение выглядит так:

```c
// linux: arch/x86/kernel/kprobes/core.c
	if (p->ainsn.emulate_op) {
		p->ainsn.emulate_op(p, regs);
		kprobe_post_process(p, regs, kcb);
		return;
	}

	/* Disable interrupt, and set ip register on trampoline */
	regs->flags &= ~X86_EFLAGS_IF;
	regs->ip = (unsigned long)p->ainsn.insn;
```

- Инструкции, которые зависят от своего адреса — `call`, `jmp`,
  условные переходы, `ret`, `push`/`pop` флагов, — нельзя выполнить
  в другом месте: относительный переход из слота ушёл бы не туда. Их
  ядро **эмулирует**: `emulate_op` (например,
  `kprobe_emulate_call()`) меняет `regs` так, как изменила бы их
  инструкция.
- Остальные инструкции выполняются **вне своего места** (out of line):
  `regs->ip` указывает на слот, прерывания запрещены. После возврата
  из исключения процессор выполняет копию инструкции и натыкается на
  второй `int3` за ней. Обработчик видит, что `ip` внутри слота
  текущей kprobe (ветка `kprobe_is_ss()` в `kprobe_int3_handler()`),
  вызывает `post_handler` и возвращает `ip` на следующую инструкцию
  в оригинальном коде. Инструкции с адресацией относительно `rip`
  при копировании исправляются (смещение пересчитывается под адрес
  слота).

Цена — два исключения на каждое срабатывание, порядка микросекунды.

### Оптимизированные kprobes

Исключение дорого, поэтому ядро старается заменить `int3` на
**переход**. Если на месте точки и после неё помещается
пятибайтовый `jmp rel32`, ядро строит **detour buffer**: код, который
сохраняет регистры в `pt_regs`, вызывает обработчик, затем выполняет
скопированные инструкции, вытесненные переходом, и прыгает обратно
за них. Получается та же логика без исключений. Это и есть
оптимизированная kprobe (`CONFIG_OPTPROBES`).

Пять байт перехода затирают не одну, а несколько инструкций, и это
опасно: если где-то в функции есть переход **внутрь** затёртого
диапазона, он попадёт в середину `jmp`. Поэтому
`can_optimize()` декодирует **всю функцию**:

```c
// linux: arch/x86/kernel/kprobes/opt.c
	/* Decode instructions */
	addr = paddr - offset;
	while (addr < paddr - offset + size) { /* Decode until function end */
		unsigned long recovered_insn;
		int ret;

		if (search_exception_tables(addr))
			/*
			 * Since some fixup code will jumps into this function,
			 * we can't optimize kprobe in this function.
			 */
			return 0;
...
		if (insn_jump_into_range(&insn, paddr + INT3_INSN_SIZE,
					 DISP32_SIZE))
			return 0;
		addr += insn.length;
	}
```

- `search_exception_tables()` — у функции есть записи в таблице
  исключений (код, который при page fault на копировании из user
  space прыгает на обработчик). Такой обработчик может перейти куда
  угодно внутри функции, и функция не оптимизируется.
- `insn_jump_into_range()` проверяет, не ведёт ли какой-нибудь
  переход в байты 1–4 после точки.

Оптимизация выполняется не сразу: сначала kprobe взводится обычным
`int3`, а через `OPTIMIZE_DELAY` (5 jiffies) рабочий поток
`kprobe_optimizer()` пакетно заменяет точки на переходы. Перед заменой
ядро ждёт, пока все задачи гарантированно выйдут из затираемого
диапазона (через `synchronize_rcu_tasks()`): задача, вытесненная
посреди этих байтов, после возобновления выполнила бы обломок
`jmp`.

### kprobe на ftrace

Самая частая kprobe — на **первую** инструкцию функции. А там уже
стоит пятибайтовая точка `__fentry__`. Ставить `int3` поверх NOP,
которую ftrace сам может переписать, было бы конфликтом, и с
`CONFIG_KPROBES_ON_FTRACE` ядро поступает иначе: если адрес kprobe
совпадает с точкой ftrace, kprobe регистрирует `ftrace_ops` с
фильтром на эту функцию и получает управление от `ftrace_caller`:

```c
// linux: arch/x86/kernel/kprobes/ftrace.c
	p = get_kprobe((kprobe_opcode_t *)ip);
	if (unlikely(!p) || kprobe_disabled(p))
		goto out;

	kcb = get_kprobe_ctlblk();
	if (kprobe_running()) {
		kprobes_inc_nmissed_count(p);
	} else {
		unsigned long orig_ip = instruction_pointer(regs);

		/* Kprobe handler expects regs->ip = ip + 1 as breakpoint hit */
		instruction_pointer_set(regs, ip + INT3_INSN_SIZE);

		__this_cpu_write(current_kprobe, p);
		kcb->kprobe_status = KPROBE_HIT_ACTIVE;
		if (!p->pre_handler || !p->pre_handler(p, regs)) {
```

Обработчик **притворяется** точкой останова: выставляет
`regs->ip = ip + 1`, как было бы после `int3`, чтобы `pre_handler`
не заметил разницы. Выполнять вытесненную инструкцию не нужно — на
месте точки NOP. Такая kprobe стоит как вызов ftrace, без исключений.
Ftrace вызывает обработчики через `ftrace_regs_caller`, который
сохраняет полный `pt_regs`: kprobe-обработчики рассчитывают на все
регистры.

### kretprobe и rethook

**Kretprobe** срабатывает при **возврате** из функции. Механизм —
тот же, что у function_graph: kprobe на входе подменяет адрес
возврата на стеке. В ядре 7.0 это общий механизм **rethook**:

```c
// linux: arch/x86/kernel/rethook.c
void arch_rethook_prepare(struct rethook_node *rh, struct pt_regs *regs, bool mcount)
{
	unsigned long *stack = (unsigned long *)regs->sp;

	rh->ret_addr = stack[0];
	rh->frame = regs->sp;

	/* Replace the return addr with trampoline addr */
	stack[0] = (unsigned long) arch_rethook_trampoline;
}
```

`regs->sp` на входе в функцию указывает ровно на адрес возврата.
Настоящий адрес сохраняется в `rethook_node` — заранее выделенном
узле из пула, — а на его место пишется адрес trampoline. Когда
функция вернётся, trampoline вызовет обработчик kretprobe с
регистрами (возвращаемое значение — в `regs->ax`) и прыгнет по
сохранённому адресу. Узлы выделяются заранее, потому что обработчик
kprobe не может вызывать аллокатор (он работает в контексте
исключения). Их число — поле `maxactive`: сколько вызовов функции
могут быть одновременно «в полёте» на всех CPU. Если узлов не
хватило, возврат не отслеживается и увеличивается `nmissed`.

### fprobe

Kprobe на входе функции через ftrace и kretprobe через rethook — это
две точки, два обработчика и `pt_regs` на каждое срабатывание. Если
нужно наблюдать сотни функций одновременно (типичная задача eBPF),
накладные расходы складываются. **Fprobe** — более лёгкий интерфейс,
построенный прямо на function_graph: один объект `struct fprobe`
регистрирует обработчики входа и выхода сразу для **множества**
функций (по списку адресов или шаблону), получает `ftrace_regs`
(только регистры аргументов и стека, без полного `pt_regs`) и
использует теневой стек fgraph вместо узлов rethook. Через fprobe
работают события `f:` в `dynamic_events` и eBPF-программы
`kprobe_multi`, которые bpftrace использует для шаблонов вроде
`kprobe:vfs_*`.

### Что нельзя трассировать

Некоторые места ядра трогать kprobes нельзя: сам код kprobes,
обработчик `int3`, вход в ядро до того, как установлен стек и
`pt_regs`, код, работающий при выключенном RCU. Если поставить туда
`int3`, обработчик сам вызовет `int3` и уйдёт в бесконечную рекурсию.
Такие функции помечаются макросом `NOKPROBE_SYMBOL()` (в
`core.c` он стоит сразу после `kprobe_int3_handler()`), который кладёт адрес функции в
специальную секцию, или атрибутом `__kprobes`, который переносит
функцию в отдельную секцию `.kprobes.text`. Вместе с секциями
`.entry.text`, `.noinstr.text` они образуют **blacklist**, и
`register_kprobe()` откажет с `-EINVAL`. Список виден в debugfs:

```text
# grep -wE 'oops_begin|exc_int3|kprobe_int3_handler' /sys/kernel/debug/kprobes/blacklist
0xffffffff9a036b40-0xffffffff9a036c10	oops_begin
0xffffffff9a07c2e0-0xffffffff9a07c5a0	kprobe_int3_handler
0xffffffff9affb2e0-0xffffffff9affb3b0	exc_int3
```

Нельзя поставить kprobe и в середину инструкции: ядро декодирует
функцию от начала до нужного адреса и проверяет, что адрес попадает
на границу инструкции, — иначе `-EILSEQ`.

### Модуль `kp_demo` и список kprobes

Посмотрим на kprobe и kretprobe из модуля. Модуль `kp_demo` ставит
обе на `kernel_clone()` — функцию, через которую проходят `fork()`,
`clone()` и создание потоков ядра (см. главу 5):

```c
{{#include ../../examples/24-tracing/kp_demo.c:pre}}
```

```c
{{#include ../../examples/24-tracing/kp_demo.c:ret}}
```

`pre()` только увеличивает атомарный счётчик: обработчик kprobe
выполняется с запрещённым вытеснением и не может спать. `ret()`
печатает имя и PID задачи и возвращаемое значение `kernel_clone()` —
PID созданного потомка, — которое `regs_return_value()` берёт из
`regs->ax`.

```text
# insmod kp_demo.ko
# ls > /dev/null
# date > /dev/null
# rmmod kp_demo
# dmesg | grep kp_demo
[10833.412051] kp_demo: kprobe at kernel_clone+0x0/0x3c0 (ffffffff9a2c4d10)
[10834.919236] kp_demo: bash[1977] kernel_clone() = 49234
[10836.305871] kp_demo: bash[1977] kernel_clone() = 49235
[10836.312708] kp_demo: 2 hits, 0 missed returns
```

Пока модуль загружен, все kprobes системы видны в debugfs:

```text
# cat /sys/kernel/debug/kprobes/list
ffffffff9a2c4d10  k  kernel_clone+0x0    [FTRACE]
ffffffff9a2c4d10  r  kernel_clone+0x0    [FTRACE]
```

`k` — kprobe, `r` — kretprobe, и обе помечены `[FTRACE]`: адрес
`kernel_clone+0x0` — это точка `__fentry__`, поэтому `int3` не
понадобился. В ядре Ubuntu `CONFIG_X86_KERNEL_IBT` выключен, и
функции начинаются прямо с вызова `__fentry__` (как `tick()` в
дизассемблере `tp_demo.o`); в ядре с IBT функция
`arch_adjust_kprobe_addr()` сама сдвинула бы такую kprobe на 4 байта,
за `endbr64`.
Kprobe в середине функции была бы помечена `[OPTIMIZED]`, если
удалось заменить `int3` переходом, или осталась бы без пометки.

## uprobes

### Точка в файле, а не в процессе

**Uprobe** — kprobe для кода user space: точка останова в программе
или библиотеке, обработчик которой выполняется **в ядре**. Им
пользуются `uprobe_events`, `perf probe -x`, eBPF (bpftrace
`uprobe:/bin/bash:readline`) и многие профилировщики. В отличие от
отладчика на `ptrace` (см. главу 3), uprobe не требует присоединяться
к процессу и не останавливает его: обработчик выполняется в контексте
задачи, которая наткнулась на точку, и задача продолжает работу.

Главное отличие от kprobe — **где** задана точка. Код ядра один, а код
программы в каждом процессе отображён по своему адресу (ASLR) и
может быть отображён во многих процессах сразу. Поэтому uprobe
задаётся не адресом, а парой **inode файла и смещение в нём**:

```c
// linux: kernel/events/uprobes.c
struct uprobe {
	struct rb_node		rb_node;	/* node in the rb tree */
	refcount_t		ref;
	struct rw_semaphore	register_rwsem;
	struct rw_semaphore	consumer_rwsem;
	struct list_head	pending_list;
	struct list_head	consumers;
	struct inode		*inode;		/* Also hold a ref to inode */
...
	loff_t			offset;
	loff_t			ref_ctr_offset;
	unsigned long		flags;		/* "unsigned long" so bitops work */
```

- `inode` и `offset` — ключ, по которому uprobes хранятся в
  красно-чёрном дереве (`rb_node`). Uprobe на `/usr/bin/bash` по
  смещению 0x8e5c0 — одна и та же для всех процессов, запустивших
  bash, и для тех, что запустят его позже.
- `consumers` — список обработчиков: на одну точку могут быть
  подписаны событие tracefs, perf и eBPF-программа.
- `ref_ctr_offset` — смещение счётчика-семафора для USDT (о них
  ниже).

Смещение — это **смещение в файле**, а не виртуальный адрес. Для
обычной программы они часто совпадают, но не обязаны: посмотрим на
нашу `target`:

```text
$ nm build/target | grep ' T step'
0000000000001190 T step
$ readelf -lW build/target | grep LOAD
  LOAD           0x000000 0x0000000000000000 0x0000000000000000 0x000628 0x000628 R   0x1000
  LOAD           0x001000 0x0000000000001000 0x0000000000001000 0x0001a9 0x0001a9 R E 0x1000
  LOAD           0x002000 0x0000000000002000 0x0000000000002000 0x000158 0x000158 R   0x1000
  LOAD           0x003db8 0x0000000000003db8 0x0000000000003db8 0x000258 0x000260 RW  0x1000
```

Исполняемый сегмент (`R E`) лежит в файле со смещения 0x1000 и
отображается по виртуальному адресу 0x1000 (относительно базы PIE),
поэтому для `step()` виртуальный адрес 0x1190 и смещение в файле
совпадают. Если бы сегмент начинался со смещения 0x1000 по адресу
0x401000, смещение пришлось бы пересчитать: `адрес − vaddr сегмента +
offset сегмента`.

### Установка: точка в странице page cache

Регистрация uprobe (`uprobe_register()`) обходит все процессы, в
которых файл уже отображён, и ставит точку в каждом; для будущих
отображений ядро вызывает `uprobe_mmap()` из `mmap()`, и точка
ставится при отображении файла. Поставить точку — значит записать
`int3` (`0xcc`) в код программы. Но код отображён из page cache файла
(см. главу 11) только на чтение и общий для всех процессов: запись
прямо в страницу page cache изменила бы **сам файл** на диске.
Поэтому ядро делает то же, что делает отладчик через `ptrace` и
`/proc/<pid>/mem`, — copy-on-write (см. главу 9):

```c
// linux: kernel/events/uprobes.c
	/*
	 * When registering, we have to break COW to get an exclusive anonymous
	 * page that we can safely modify. Use FOLL_WRITE to trigger a write
	 * fault if required. When unregistering, we might be lucky and the
	 * anon page is already gone. So defer write faults until really
	 * required. Use FOLL_SPLIT_PMD, because __uprobe_write()
```

`get_user_pages_remote()` с флагами `FOLL_FORCE | FOLL_WRITE`
вызывает в чужом адресном пространстве page fault на запись. Обработчик
видит частное (`MAP_PRIVATE`) отображение файла и делает копию:
процесс получает собственную анонимную страницу с копией кода, и
`int3` пишется уже в неё. Файл и page cache остаются нетронутыми,
другие процессы, не попавшие под uprobe, — тоже. Цена — по
анонимной странице на каждую страницу кода с точкой в каждом
процессе. При снятии uprobe байт возвращается на место, и, если
страница снова совпадает с файлом, ядро может выбросить копию.

### Срабатывание: `int3`, `TIF_UPROBE`, XOL

Процессор выполняет `int3` в user space, исключение #BP приходит в
ядро. Работы в обработчике исключения минимум:
`uprobe_pre_sstep_notifier()` ставит задаче флаг `TIF_UPROBE` и
возвращается. Основная работа выполняется позже — на пути возврата в
user space, где ядро проверяет флаги задачи (как мы видели в главе 3,
`_TIF_UPROBE` — один из флагов `exit_to_user_mode_loop()`):

```c
// linux: kernel/events/uprobes.c
void uprobe_notify_resume(struct pt_regs *regs)
{
	struct uprobe_task *utask;

	clear_thread_flag(TIF_UPROBE);

	utask = current->utask;
	if (utask && utask->active_uprobe)
		handle_singlestep(utask, regs);
	else
		handle_swbp(regs);
}
```

Почему не прямо в обработчике исключения? Обработчик uprobe должен
уметь спать: читать память процесса (аргументы-строки), которая
может быть выгружена, брать блокировки `mmap_lock`. В контексте
исключения это неудобно, а на пути возврата в user space задача
находится в обычном контексте процесса.

`handle_swbp()` находит uprobe по адресу:

```c
// linux: kernel/events/uprobes.c
	uprobe = find_active_uprobe_rcu(bp_vaddr, &is_swbp);
	if (!uprobe) {
		if (is_swbp > 0) {
			/* No matching uprobe; signal SIGTRAP. */
			force_sig(SIGTRAP);
...
	handler_chain(uprobe, regs);

	/* Try to optimize after first hit. */
	arch_uprobe_optimize(&uprobe->arch, bp_vaddr);
...
	if (arch_uprobe_skip_sstep(&uprobe->arch, regs))
		goto out;

	if (pre_ssout(uprobe, regs, bp_vaddr))
		goto out;
```

1. `find_active_uprobe_rcu()` превращает адрес в пару (inode,
   смещение) через VMA (см. главу 9) и ищет uprobe в дереве. Если
   uprobe нет, а по адресу действительно `int3`, — это точка,
   поставленная самой программой или отладчиком, и задача получает
   обычный `SIGTRAP`.
2. `handler_chain()` вызывает всех потребителей: запись события,
   eBPF-программу.
3. `arch_uprobe_optimize()` — новинка последних версий, о ней ниже.
4. Вытесненную инструкцию нужно выполнить. Простые инструкции
   (`nop`, `push`, переходы) x86 **эмулирует**
   (`arch_uprobe_skip_sstep()`). Остальные выполняются **вне своего
   места**, как в kprobes: `pre_ssout()` копирует инструкцию в слот
   **XOL area** (execute out of line) — специальную страницу,
   которую ядро при первом срабатывании отображает в адресное
   пространство процесса (в `/proc/<pid>/maps` она видна как
   `[uprobes]`), — переводит `ip` на слот и включает флаг
   пошагового выполнения TF. Процессор выполняет одну инструкцию,
   возникает исключение #DB, флаг `TIF_UPROBE` снова поставлен, и
   `handle_singlestep()` возвращает `ip` к следующей инструкции в
   оригинальном коде (с поправкой для переходов и адресации от
   `rip`).

Слоты XOL выделяются на каждый поток отдельно: в многопоточной
программе другой поток может в этот момент выполнять тот же код, и
`int3` на месте оригинала должен оставаться всё время.

Срабатывание uprobe — минимум два исключения и два прохода через
ядро, порядка нескольких микросекунд. Поэтому uprobe на функцию,
которую вызывают миллионы раз в секунду, заметно замедлит программу.

### uretprobe и оптимизации 7.0

**Uretprobe** — точка на возврате из функции. Как и у kretprobe, на
входе ядро подменяет адрес возврата на стеке процесса адресом
trampoline в той же странице XOL; при возврате функция попадает в
trampoline, и ядро вызывает обработчик. Настоящие адреса хранятся в
`utask->return_instances`. В x86-64 trampoline раньше содержал
`int3`; с Linux 6.11 он выполняет системный вызов `uretprobe` (номер
335), который вдвое дешевле исключения.

В ядре 7.0 оптимизирован и вход. Если точка стоит на десятибайтовой
инструкции NOP определённой формы (так компиляторы и библиотеки
оформляют точки USDT), после первого срабатывания
`arch_uprobe_optimize()` заменяет её на пару `lea` + `call` к
trampoline, который делает системный вызов `uprobe` (номер 336):

```text
$ grep -E '^33[56]' .cache/linux-source-7.0.0/arch/x86/entry/syscalls/syscall_64.tbl
335	common	uretprobe		sys_uretprobe
336	common	uprobe			sys_uprobe
```

Обычный системный вызов вместо двух исключений сокращает цену
срабатывания в несколько раз. Эти вызовы бессмысленно делать
вручную: ядро проверяет, что они пришли из своего trampoline, и
иначе `uprobe` возвращает ошибку `EPROTO`, а `uretprobe` посылает
процессу `SIGILL`.

### `uprobe_events` и USDT

Поставим uprobe на `step()` в нашей программе через tracefs. Формат
тот же, что у `kprobe_events`, только вместо символа — путь и
смещение в файле:

```text
# cd /sys/kernel/tracing
# echo 'p:step /home/user/examples/24-tracing/build/target:0x1190 i=%di:s32' > uprobe_events
# echo 'r:step_ret /home/user/examples/24-tracing/build/target:0x1190 ret=$retval:s32' >> uprobe_events
# echo 1 > events/uprobes/enable
# /home/user/examples/24-tracing/build/target
sum = 30
# cat trace | grep -v '^#'
          target-49581   [003] ..... 11012.441210: step: (0x5f2d1c2a7190) i=0
          target-49581   [003] ..... 11012.441223: step_ret: (0x5f2d1c2a7076 <- 0x5f2d1c2a7190) ret=0
          target-49581   [003] ..... 11012.441226: step: (0x5f2d1c2a7190) i=1
          target-49581   [003] ..... 11012.441230: step_ret: (0x5f2d1c2a7076 <- 0x5f2d1c2a7190) ret=1
...
          target-49581   [003] ..... 11012.441251: step_ret: (0x5f2d1c2a7076 <- 0x5f2d1c2a7190) ret=16
# echo 0 > events/uprobes/enable
# echo > uprobe_events
```

`%di:s32` — регистр `rdi` (первый аргумент по ABI x86-64) как
знаковое 32-битное число. В событии возврата видны адрес возврата в
`main()` и адрес функции. Uprobe создана до запуска программы:
`target` получила точку в момент `mmap()` своего файла через
`uprobe_mmap()`. Флаги контекста пустые (`.....`): запись делается в
обычном контексте процесса, на пути возврата в user space.

**USDT** (User Statically Defined Tracing) — статические точки в
программах, аналог tracepoints для user space. Макрос `DTRACE_PROBE()`
из `<sys/sdt.h>` (пакет `systemtap-sdt-dev`) вставляет в код
инструкцию NOP и записывает её адрес, имя точки и описание
аргументов в ELF-заметку `.note.stapsdt`. Такие точки есть в glibc
(`libc:setjmp`, `libc:memory_mallopt`), в PostgreSQL, Python,
OpenJDK. Пока трассировщик не подключён, NOP ничего не стоит; при
подключении на неё ставится обычная uprobe. Если точка дорогая
(например, готовит аргументы), программа может проверить
**семафор** — счётчик, который ядро увеличивает при установке uprobe
(поле `ref_ctr_offset` в `struct uprobe`). Список точек показывает
`readelf -n` или `bpftrace -l 'usdt:/path/to/binary:*'`.

### Модель на `ptrace`: `bptrace`

Механизм точки останова можно воспроизвести в user space без root —
через `ptrace`, как это делают отладчики. Программа `bptrace.c`
запускает целевую программу под трассировкой, ставит `int3` на
функцию по смещению и считает срабатывания. Установка точки:

```c
{{#include ../../examples/24-tracing/bptrace.c:arm}}
```

`PTRACE_PEEKTEXT` читает восемь байт кода процесса, `PTRACE_POKETEXT`
пишет их обратно с `0xcc` в младшем байте. Внутри ядра
`PTRACE_POKETEXT` выполняет тот же `get_user_pages_remote()` с
`FOLL_FORCE`, что и uprobes, — с той же COW-копией страницы.

Основной цикл:

```c
{{#include ../../examples/24-tracing/bptrace.c:loop}}
```

1. Трассируемый процесс выполняет `int3`, ядро посылает ему `SIGTRAP`,
   и он останавливается; `waitpid()` в трассировщике возвращается.
2. `rip` указывает за `int3`, поэтому точка — `rip − 1`.
3. Чтобы продолжить, нужно выполнить вытесненную инструкцию.
   Отладчик делает это «на месте»: возвращает исходный байт, отводит
   `rip` назад, выполняет одну инструкцию (`PTRACE_SINGLESTEP`
   включает флаг TF) и снова ставит `int3`.

Запустим:

```text
$ build/bptrace 0x$(nm build/target | awk '$3 == "step" { print $1 }') build/target
probe at 0x59f7f47c6190 (base + 0x1190), original byte 0xf3
hit 1: rip=0x59f7f47c6190 rdi=0
hit 2: rip=0x59f7f47c6190 rdi=1
hit 3: rip=0x59f7f47c6190 rdi=2
hit 4: rip=0x59f7f47c6190 rdi=3
hit 5: rip=0x59f7f47c6190 rdi=4
sum = 30
target exited with 0, 5 hits
```

Исходный байт `0xf3` — первый байт `endbr64` (`f3 0f 1e fa`). Пять
срабатываний с аргументами 0–4 — ровно цикл в `main()`. Сравним с
uprobes. Отладчик выполняет инструкцию на месте, и в
многопоточной программе другой поток мог бы пройти мимо снятой точки
— uprobes поэтому используют XOL-слоты и никогда не убирают `int3`.
Каждое срабатывание здесь — два переключения в другой процесс (стоп,
`waitpid`, продолжение), а uprobe обрабатывается внутри ядра в
контексте самой задачи. Отсюда разница в цене на два-три порядка, и
отсюда же то, что `strace` заметно замедляет программу, а
трассировка через uprobes и eBPF — почти нет.

## eBPF: устройство

### От cBPF к eBPF

История BPF начинается в 1992 году с фильтров пакетов для `tcpdump`.
Чтобы не копировать в user space каждый пакет и не решать там,
нужен ли он, фильтр (`tcp port 80`) компилировался в маленькую
программу для простой виртуальной машины — Berkeley Packet Filter, —
и ядро выполняло её над каждым пакетом. У машины были два 32-битных
регистра, память на 16 слов и только переходы вперёд, поэтому любая
программа гарантированно завершалась. Этот классический BPF
(**cBPF**) жив до сих пор: на нём работают фильтры `SO_ATTACH_FILTER`
и seccomp (см. главу 22).

В 2014 году (Linux 3.18) появился **eBPF** (extended BPF): новая
машина с 64-битными регистрами, близкая к настоящим процессорам,
чтобы её можно было почти один к одному переводить в машинный код;
вызовы функций ядра; общие структуры данных (maps); и вместо простых
ограничений — **verifier**, статический анализатор, который
доказывает безопасность программы. С тех пор eBPF стал
универсальным способом безопасно выполнять пользовательский код в
ядре: трассировка, сетевая обработка (XDP, tc), политики безопасности
(BPF LSM), планировщики (sched_ext, глава 7). Внутри ядра cBPF
теперь транслируется в eBPF, и слово «BPF» обычно означает именно
eBPF.

### Машина eBPF

У виртуальной машины eBPF:

- 11 64-битных регистров: `r0` — возвращаемое значение функций и
  программы; `r1`–`r5` — аргументы вызовов (при входе в программу в
  `r1` лежит **контекст** — указатель на данные точки подключения);
  `r6`–`r9` — сохраняемые при вызовах; `r10` — указатель кадра стека,
  только для чтения;
- стек на 512 байт;
- инструкции фиксированной длины 8 байт (кроме загрузки 64-битной
  константы, которая занимает два слота).

Формат инструкции — структура `struct bpf_insn` из `<linux/bpf.h>`:
восьмибитный код операции, два четырёхбитных номера регистров
(`dst_reg`, `src_reg`), 16-битное смещение `off` и 32-битная
константа `imm`. Код операции делится на класс (`BPF_ALU64`,
`BPF_JMP`, `BPF_LDX`, `BPF_STX`, …), операцию (`BPF_ADD`, `BPF_MOV`,
`BPF_JEQ`, …) и источник (`BPF_K` — константа, `BPF_X` — регистр).
Наша программа `bpfcount.c` строит инструкции такими же макросами,
как ядро в `include/linux/filter.h`:

```c
{{#include ../../examples/24-tracing/bpfcount.c:macros}}
```

Особая инструкция — `BPF_LD | BPF_DW | BPF_IMM` с
`src_reg = BPF_PSEUDO_MAP_FD`: «загрузить в регистр указатель на
map с таким file descriptor». Программа не знает адресов в ядре и
ссылается на map по fd, а verifier при загрузке заменяет fd на
настоящий адрес объекта.

Регистры eBPF отображаются на регистры x86-64 так, что вызов
функции ядра из программы — это обычный `call` по ABI x86-64, без
перекладывания аргументов:

```c
// linux: arch/x86/net/bpf_jit_comp.c
static const int reg2hex[] = {
	[BPF_REG_0] = 0,  /* RAX */
	[BPF_REG_1] = 7,  /* RDI */
	[BPF_REG_2] = 6,  /* RSI */
	[BPF_REG_3] = 2,  /* RDX */
	[BPF_REG_4] = 1,  /* RCX */
	[BPF_REG_5] = 0,  /* R8  */
	[BPF_REG_6] = 3,  /* RBX callee saved */
	[BPF_REG_7] = 5,  /* R13 callee saved */
	[BPF_REG_8] = 6,  /* R14 callee saved */
	[BPF_REG_9] = 7,  /* R15 callee saved */
	[BPF_REG_FP] = 5, /* RBP readonly */
```

`r0` → `rax` (возвращаемое значение), `r1`–`r5` → `rdi`, `rsi`,
`rdx`, `rcx`, `r8` (первые пять аргументов по ABI), `r6`–`r9` →
регистры, которые вызываемая функция обязана сохранить, `r10` →
`rbp`. Числа — номера регистров в кодировке x86 (старший бит для
`r8`–`r15` добавляется отдельно).

### Системный вызов `bpf()` и объекты

Всё управление eBPF — один системный вызов `bpf(cmd, attr, size)`,
где `cmd` — команда (`BPF_MAP_CREATE`, `BPF_PROG_LOAD`,
`BPF_MAP_LOOKUP_ELEM`, `BPF_LINK_CREATE`, `BPF_OBJ_PIN`,
`BPF_BTF_LOAD`, …), а `attr` — объединение структур для всех команд.
Вызов создаёт **объекты** четырёх видов, и каждый представлен file
descriptor:

- **program** — загруженная и проверенная программа;
- **map** — структура данных в памяти ядра;
- **link** — связь программы с точкой подключения;
- **BTF** — описание типов.

Объект живёт, пока на него есть ссылки: открытые fd, ссылки из других
объектов (программа держит свои maps), подключение к точке, или
**закрепление** (pin) в файловой системе `bpffs`
(`/sys/fs/bpf/...`), которое позволяет объекту пережить процесс,
создавший его. Когда наша программа `bpfcount` завершается, её
сокет, программа и map исчезают — если только их не закрепить.

Загрузка программы начинается с проверки прав:

```c
// linux: kernel/bpf/syscall.c
	if (sysctl_unprivileged_bpf_disabled && !bpf_cap)
		goto put_token;

	if (attr->insn_cnt == 0 ||
	    attr->insn_cnt > (bpf_cap ? BPF_COMPLEXITY_LIMIT_INSNS : BPF_MAXINSNS)) {
		err = -E2BIG;
		goto put_token;
	}
	if (type != BPF_PROG_TYPE_SOCKET_FILTER &&
	    type != BPF_PROG_TYPE_CGROUP_SKB &&
	    !bpf_cap)
		goto put_token;

	if (is_net_admin_prog_type(type) && !bpf_token_capable(token, CAP_NET_ADMIN))
		goto put_token;
	if (is_perfmon_prog_type(type) && !bpf_token_capable(token, CAP_PERFMON))
		goto put_token;
```

- `bpf_cap` — есть ли `CAP_BPF` (или `CAP_SYS_ADMIN`) в user namespace
  токена; токен BPF (`BPF_TOKEN_CREATE`) позволяет делегировать права
  на eBPF в контейнер.
- При `unprivileged_bpf_disabled` без `CAP_BPF` — отказ `EPERM`.
  Именно его получила наша программа в контейнере.
- Без `CAP_BPF` программа не длиннее 4096 инструкций и только двух
  типов — фильтр сокета и фильтр cgroup: так было устроено
  непривилегированное eBPF до того, как дистрибутивы его выключили.
- Программам трассировки (kprobe, tracepoint, perf_event, …) нужна
  `CAP_PERFMON`, сетевым — `CAP_NET_ADMIN`.

### Verifier

После проверки прав программа попадает в `bpf_check()`
(`kernel/bpf/verifier.c`, более 26 тысяч строк). Verifier должен
доказать, что программа:

- **завершается**: в графе потока управления нет недостижимых
  инструкций, а циклы допускаются, только если verifier может
  доказать их ограниченность;
- **не обращается к памяти незаконно**: каждое чтение и запись — по
  указателю известного типа и в пределах известных границ;
- **вызывает только разрешённые функции** с аргументами правильных
  типов;
- **не утекает адресами ядра** в map или в пакет (для
  непривилегированных программ);
- **освобождает всё, что взяла**: ссылки на объекты, блокировки.

Сначала `check_cfg()` строит граф переходов и проверяет его
(отсутствие недостижимых инструкций, переходов за пределы программы).
Главная работа — `do_check()`: **символическое выполнение** программы
по всем путям. Для каждого регистра verifier хранит состояние
`struct bpf_reg_state`: **тип** значения (`SCALAR_VALUE` — число,
`PTR_TO_CTX` — контекст, `PTR_TO_STACK`, `PTR_TO_MAP_VALUE`,
`PTR_TO_PACKET` и т. д., с флагом `PTR_MAYBE_NULL`), для указателей —
смещение, для чисел — диапазоны (знаковые и беззнаковые минимум и
максимум) и **tnum** — известные и неизвестные биты. На каждой
инструкции состояние обновляется: сложение указателя со смещением
сдвигает смещение, сравнение `if r0 == 0` в одной ветке делает `r0`
нулём, а в другой снимает с указателя флаг «может быть NULL».

```c
// linux: kernel/bpf/verifier.c
	for (;;) {
		struct bpf_insn *insn;
		struct bpf_insn_aux_data *insn_aux;
		int err, marks_err;

		/* reset current history entry on each new instruction */
		env->cur_hist_ent = NULL;

		env->prev_insn_idx = prev_insn_idx;
		if (env->insn_idx >= insn_cnt) {
			verbose(env, "invalid insn idx %d insn_cnt %d\n",
				env->insn_idx, insn_cnt);
			return -EFAULT;
		}

		insn = &insns[env->insn_idx];
		insn_aux = &env->insn_aux_data[env->insn_idx];

		account_processed_insn(env);

		if (env->insn_processed > BPF_COMPLEXITY_LIMIT_INSNS) {
			verbose(env,
				"BPF program is too large. Processed %d insn\n",
				env->insn_processed);
			return -E2BIG;
		}
```

- Цикл обходит инструкции текущего пути. На каждом условном переходе
  одна ветка кладётся в стек на будущее (вместе с копией состояния), и
  verifier продолжает по другой; когда путь доходит до `exit`, из
  стека достаётся следующая ветка.
- `BPF_COMPLEXITY_LIMIT_INSNS` — миллион **обработанных** инструкций
  на все пути вместе. Число путей растёт экспоненциально с числом
  ветвлений, и без лимита verifier можно было бы заставить работать
  бесконечно.
- Чтобы путей было меньше, работает **отсечение** (pruning): в
  некоторых точках (`is_prune_point()`) verifier запоминает состояния,
  и если новое состояние в той же точке «не шире» уже проверенного
  (`is_state_visited()`), путь дальше не проверяется — он заведомо
  безопасен.

Каждый доступ к памяти проверяет `check_mem_access()`; если тип
указателя не допускает доступа, verifier отказывает:

```c
// linux: kernel/bpf/verifier.c
	} else {
		verbose(env, "R%d invalid mem access '%s'\n", regno,
			reg_type_str(env, reg->type));
		return -EACCES;
	}
```

Посмотрим на это на нашей программе. Вариант `--bad` заменяет
проверку `if (r0 == 0) goto out` безобидной инструкцией `r1 = 1`, и
программа обращается к результату `bpf_map_lookup_elem()`, не
проверив его на NULL:

```text
# build/bpfcount --bad
BPF_PROG_LOAD: Permission denied
0: R1=ctx() R10=fp0
0: (bf) r6 = r1                       ; R1=ctx() R6_w=ctx()
1: (61) r7 = *(u32 *)(r6 +0)          ; R6_w=ctx() R7_w=scalar(smin=0,smax=umax=0xffffffff,var_off=(0x0; 0xffffffff))
2: (61) r8 = *(u32 *)(r6 +4)          ; R6_w=ctx() R8_w=scalar(smin=0,smax=umax=0xffffffff,var_off=(0x0; 0xffffffff))
3: (63) *(u32 *)(r10 -4) = r8         ; R8_w=scalar(smin=0,smax=umax=0xffffffff,var_off=(0x0; 0xffffffff)) R10=fp0 fp-8=mmmm????
4: (bf) r2 = r10                      ; R2_w=fp0 R10=fp0
5: (07) r2 += -4                      ; R2_w=fp-4
6: (18) r1 = 0xffff8f2e5c3d8000       ; R1_w=map_ptr(ks=4,vs=16)
8: (85) call bpf_map_lookup_elem#1    ; R0_w=map_value_or_null(id=1,ks=4,vs=16)
9: (b7) r1 = 1                        ; R1_w=1
10: (b7) r1 = 1                       ; R1_w=1
11: (db) lock *(u64 *)(r0 +0) += r1
R0 invalid mem access 'map_value_or_null'
processed 11 insns (limit 1000000) max_states_per_insn 0 total_states 0 peak_states 0 mark_read 0
```

Журнал verifier — трасса символического выполнения. После каждой
инструкции — состояние изменённых регистров: `r1` при входе — `ctx()`
(указатель на `__sk_buff`), `r7` и `r8` после чтения полей контекста —
числа в диапазоне 32 бит (`var_off=(0x0; 0xffffffff)`: известно, что
старшие 32 бита — нули, младшие неизвестны), `r2` — указатель на стек
со смещением −4, запись `fp-8=mmmm????` — в слоте стека четыре байта
произвольных данных (`m`) и четыре неинициализированных (`?`).
`r0` после вызова — `map_value_or_null`: возвращаемый тип функции
`bpf_map_lookup_elem()` объявлен как «значение из map или NULL». На
инструкции 11 программа пишет через `r0`, verifier находит тип,
который не допускает доступа, и отказывает с `EACCES`. В правильной
программе после `if r0 == 0x0 goto pc+3` в ветке продолжения `r0`
стал бы `map_value` и запись прошла бы, причём verifier проверил бы
ещё и смещение: `+0` и `+8` с размером 8 укладываются в значение
размером 16 (`vs=16`).

Ключ map здесь — `skb->pkt_type`, неизвестное verifier число. Если бы
ключ был константой (`key = 0`), а map — массивом, verifier 7.0
обошёлся бы без проверки. Решение принимается в три шага. Функция
`can_elide_value_nullness()` смотрит только на map: годятся
`BPF_MAP_TYPE_ARRAY` и `BPF_MAP_TYPE_PERCPU_ARRAY`, не вложенные в
другую map (`BPF_F_INNER_MAP`), — у массива элементы существуют
всегда, и поиск может вернуть NULL только для индекса за границей.
Затем при проверке аргумента-ключа `get_constant_map_key()` пытается
узнать значение ключа: у программы с `CAP_BPF` он должен лежать на
стеке как обнулённые байты (`STACK_ZERO`) или как сохранённый туда
регистр с известным verifier значением (`tnum_is_const()`); сохранение
регистра verifier отслеживает только по смещениям, кратным 8, а
ключ 0 по адресу `r10 - 4` подходит и так — эти байты помечаются как
нулевые. Наконец, при
разборе вызова в `check_helper_call()` флаг `PTR_MAYBE_NULL`
снимается с результата, если ключ найден и меньше `max_entries`.
У нас ключ — 32-битное поле пакета: на стеке лежат четыре байта
`STACK_MISC`, значение неизвестно, и результат остаётся
`map_value_or_null`. Поэтому пример и берёт ключ из пакета.

После `do_check()` verifier **переписывает** программу:
`convert_ctx_accesses()` заменяет обращения к полям `__sk_buff` на
обращения к настоящей `struct sk_buff` (стабильный интерфейс для
программы, внутренняя структура ядра может меняться), а
`do_misc_fixups()` встраивает простые вызовы: поиск в массиве
превращается в несколько инструкций арифметики вместо вызова
функции.

### JIT

Проверенная программа ещё не исполняется. В ядре Ubuntu включён
`CONFIG_BPF_JIT_ALWAYS_ON`: каждая программа переводится в машинный
код JIT-компилятором (`bpf_int_jit_compile()` в
`arch/x86/net/bpf_jit_comp.c`), а интерпретатор eBPF из ядра вообще
исключён — он был удобной мишенью для атак Spectre. JIT проходит
инструкции по одной и для каждой выдаёт одну-три инструкции x86-64.
Проходов несколько: сначала неизвестны расстояния переходов, и
каждый проход уточняет их, пока размеры не перестанут меняться.
Готовый код размещается в исполняемой памяти ядра (общий для
многих программ «упаковщик» `bpf_prog_pack`), только для чтения, и
получает символ `bpf_prog_<tag>_<имя>`, видимый в `/proc/kallsyms`,
perf и стеках вызовов.

Сравним три вида одной программы — байткод, переписанный verifier
байткод и машинный код — на нашем `bpfcount` (режим `--hold` держит
программу загруженной минуту):

```text
# build/bpfcount --hold &
program loaded: 15 instructions, prog fd 4, map fd 3
PACKET_HOST packets: 5, bytes: 540
# bpftool prog show name count_udp
112: socket_filter  name count_udp  tag 2a1f6d0c8e3b5947  gpl
	loaded_at 2026-12-26T11:20:41+0000  uid 0
	xlated 176B  jited 125B  memlock 4096B  map_ids 23
# bpftool prog dump xlated name count_udp
   0: (bf) r6 = r1
   1: (61) r7 = *(u32 *)(r6 +112)
   2: (71) r8 = *(u8 *)(r6 +128)
   3: (54) w8 &= 7
   4: (63) *(u32 *)(r10 -4) = r8
   5: (bf) r2 = r10
   6: (07) r2 += -4
   7: (18) r1 = map[id:23]
   9: (07) r1 += 312
  10: (61) r0 = *(u32 *)(r2 +0)
  11: (35) if r0 >= 0x8 goto pc+3
  12: (67) r0 <<= 4
  13: (0f) r0 += r1
  14: (05) goto pc+1
  15: (b7) r0 = 0
  16: (15) if r0 == 0x0 goto pc+3
  17: (b7) r1 = 1
  18: (db) lock *(u64 *)(r0 +0) += r1
  19: (db) lock *(u64 *)(r0 +8) += r7
  20: (bf) r0 = r7
  21: (95) exit
```

- Инструкция 1: `__sk_buff.len` (смещение 0) превратилась в чтение
  `sk_buff.len` по смещению 112 — результат `convert_ctx_accesses()`.
- Инструкции 2–3: `__sk_buff.pkt_type` — это трёхбитовое поле
  `sk_buff`, и чтение стало загрузкой байта и маской `& 7`.
- Инструкция 7: вместо fd map — `map[id:23]`, то есть адрес объекта.
- Инструкции 9–15: вызов `bpf_map_lookup_elem()` встроен.
  `array_map_gen_lookup()` генерирует код: адрес начала значений в
  `struct bpf_array` (+312), проверка индекса (`>= 8` — NULL), умножение
  индекса на размер значения (16, сдвиг на 4) и сложение.

```text
# bpftool prog dump jited name count_udp | head -20
bpf_prog_2a1f6d0c8e3b5947_count_udp:
   0:	nopl	(%rax,%rax)
   5:	nopl	(%rax)
   8:	pushq	%rbp
   9:	movq	%rsp, %rbp
   c:	subq	$8, %rsp
  13:	pushq	%rbx
  14:	pushq	%r13
  16:	pushq	%r14
  18:	movq	%rdi, %rbx
  1b:	movl	112(%rbx), %r13d
  1f:	movzbq	128(%rbx), %r14
  27:	andl	$7, %r14d
  2b:	movl	%r14d, -4(%rbp)
  2f:	movq	%rbp, %rsi
  32:	addq	$-4, %rsi
  36:	movabsq	$-125488912703488, %rdi
  40:	addq	$312, %rdi
  47:	movl	(%rsi), %eax
  4a:	cmpq	$8, %rax
```

Отображение регистров видно сразу: `r6` = `rbx` (`movq %rdi, %rbx` —
контекст из первого аргумента), `r7` = `r13`, `r8` = `r14`, `r10` =
`rbp`, `r2` = `rsi`, `r1` = `rdi`, `r0` = `rax`. Пятибайтовая NOP в
начале — место для перехода, через который ядро может
перенаправить вызов программы в BPF trampoline (программы `fentry`
и `fexit` можно подключать и к другим программам eBPF), как
`__fentry__` в функциях ядра. Трёхбайтовая NOP за ней занимает место
инструкции, которая у программ с tail call обнуляет счётчик
вложенных переходов.

### Maps

Программа eBPF не может выделять память и не сохраняет состояние
между запусками: стек на 512 байт живёт один вызов. Всё долговечное
хранится в **maps** — структурах данных ядра, доступных и программам
(через helpers `bpf_map_lookup_elem()`, `bpf_map_update_elem()`), и
user space (через команды `bpf()`, а у некоторых типов — через
`mmap()`). Тип map задаётся при создании; в ядре 7.0 их больше тридцати. Главные:

| Тип | Устройство | Типичное применение |
|-----|------------|---------------------|
| `HASH`, `LRU_HASH` | хеш-таблица, LRU — с вытеснением старых | счётчики по PID, по имени, по адресу |
| `ARRAY` | массив фиксированного размера, ключ — индекс | конфигурация, глобальные переменные |
| `PERCPU_HASH`, `PERCPU_ARRAY` | своя копия значения на каждом CPU | счётчики без атомарных операций |
| `RINGBUF` | общий для всех CPU кольцевой буфер, `mmap()` | передача событий в user space |
| `PERF_EVENT_ARRAY` | ссылки на per-CPU буферы perf | передача событий (старый способ) |
| `STACK_TRACE` | хранилище стеков вызовов по id | профилирование со стеками |
| `PROG_ARRAY` | массив программ | tail call — переход в другую программу |
| `LPM_TRIE` | дерево по префиксам | таблицы маршрутов, подсетей |
| `TASK_STORAGE`, `INODE_STORAGE`, `SK_STORAGE` | данные, привязанные к объекту ядра | состояние на задачу, файл, сокет |

Наш `bpfcount` использует `ARRAY` на 8 элементов по 16 байт и
атомарные сложения: программа может выполняться на нескольких CPU
одновременно, и `lock add` (инструкция `BPF_ATOMIC`) делает
приращение безопасным. Per-CPU map решили бы ту же задачу без
атомарных операций: каждый CPU пишет в свою копию, а user space при
чтении получает массив значений по CPU и складывает их сам.

Для передачи потока событий служит `RINGBUF`. Программа
резервирует место (`bpf_ringbuf_reserve()`), заполняет запись и
фиксирует её (`bpf_ringbuf_submit()`); user space отображает буфер
через `mmap()` и читает его без системных вызовов — по той же схеме
`head`/`tail`, что и буфер perf. В отличие от `PERF_EVENT_ARRAY` буфер
общий для всех CPU, поэтому события приходят в порядке их записи и
память не делится между CPU впустую.

### Program types и точки подключения

**Тип программы** (`BPF_PROG_TYPE_*`, в 7.0 их 32, не считая `UNSPEC`) определяет, что лежит в
контексте `r1`, какие helpers доступны, к каким полям контекста можно
обращаться и что значит возвращаемое значение. Для трассировки важны:

- **kprobe** — контекст `struct pt_regs`; подключается к kprobe,
  kretprobe, uprobe, uretprobe и к их «множественным» вариантам
  `kprobe_multi`/`uprobe_multi` (на основе fprobe). Аргументы функции
  программа читает из регистров.
- **tracepoint** — контекст — запись события в формате `TRACE_EVENT`
  (как в файле `format`): программа получает уже заполненные поля.
- **raw_tracepoint** и **tp_btf** — сырые аргументы tracepoint без
  копирования в запись; `tp_btf` знает их типы через BTF и может
  разыменовывать указатели напрямую.
- **tracing** — программы `fentry`, `fexit`, `fmod_ret` на входе и
  выходе **любой** функции ядра. Подключаются через **BPF
  trampoline**: ядро генерирует для функции кусок машинного кода,
  который сохраняет аргументы, вызывает программы и (для `fexit`)
  саму функцию, и направляет на него точку `__fentry__` прямым
  вызовом ftrace (`FTRACE_FL_DIRECT`). Это быстрее kprobe и даёт
  программе типизированные аргументы.
- **perf_event** — программа вызывается на каждый сэмпл события
  perf (например, 99 раз в секунду на каждом CPU): так строятся
  профилировщики, агрегирующие стеки в ядре.

Не связанные с трассировкой типы показывают, насколько общим стал
механизм: `socket_filter` (наш пример), `xdp` (обработка пакета в
драйвере до создания `sk_buff`), `sched_cls` (tc), `cgroup_skb` и
`cgroup_sock_addr` (политики cgroup), `lsm` (хуки LSM, глава 22),
`struct_ops` (реализация целой структуры функций ядра — так
устроены планировщики sched_ext и алгоритмы TCP congestion control,
глава 21).

Подключение к точке — отдельный шаг. Старый способ — через
perf: открыть событие tracepoint или kprobe `perf_event_open()` и
привязать программу `ioctl(PERF_EVENT_IOC_SET_BPF)`. Современный —
**link** (`BPF_LINK_CREATE`): объект-связь со своим fd. Связь можно
закрепить в bpffs, и тогда программа остаётся подключённой после
выхода загрузчика; связь нельзя случайно «перехватить» другой
программой, и её можно атомарно заменить новой версией.

### Helpers и kfuncs

Программа не может вызвать произвольную функцию ядра. Ей доступны
**helpers** — около двухсот функций с фиксированными номерами
(`BPF_FUNC_map_lookup_elem` = 1, …), описанных в
`include/uapi/linux/bpf.h` и потому составляющих стабильный ABI.
Каждый helper сопровождается описанием для verifier:

```c
// linux: kernel/bpf/helpers.c
BPF_CALL_2(bpf_map_lookup_elem, struct bpf_map *, map, void *, key)
{
	WARN_ON_ONCE(!bpf_rcu_lock_held());
	return (unsigned long) map->ops->map_lookup_elem(map, key);
}

const struct bpf_func_proto bpf_map_lookup_elem_proto = {
	.func		= bpf_map_lookup_elem,
	.gpl_only	= false,
	.pkt_access	= true,
	.ret_type	= RET_PTR_TO_MAP_VALUE_OR_NULL,
	.arg1_type	= ARG_CONST_MAP_PTR,
	.arg2_type	= ARG_PTR_TO_MAP_KEY,
};
```

- `BPF_CALL_2` объявляет функцию с двумя аргументами и обёртку,
  которая принимает пять 64-битных регистров `r1`–`r5`.
- `ret_type = RET_PTR_TO_MAP_VALUE_OR_NULL` — именно отсюда verifier
  знал, что `r0` после вызова — `map_value_or_null`, и потребовал
  проверку.
- `arg1_type = ARG_CONST_MAP_PTR` — первый аргумент обязан быть
  указателем на map, известным во время проверки; `ARG_PTR_TO_MAP_KEY`
  — указатель на память размером с ключ этой map (в нашем случае —
  инициализированные 4 байта на стеке).
- `gpl_only` — доступен ли helper программам с лицензией не GPL
  (`bpf_probe_read_kernel()`, `bpf_trace_printk()` и многие helpers
  трассировки — только GPL; наша программа объявляет лицензию
  `"GPL"`).

Набор helpers зависит от типа программы: функция
`get_func_proto()` каждого типа возвращает `bpf_func_proto` по номеру
или NULL. Новые helpers больше не добавляются. Вместо них с 5.13
развиваются **kfuncs** — обычные функции ядра, помеченные для eBPF:

```c
// linux: kernel/bpf/helpers.c
__bpf_kfunc struct task_struct *bpf_task_acquire(struct task_struct *p)
{
	if (refcount_inc_not_zero(&p->rcu_users))
		return p;
	return NULL;
}
```

Тип kfunc verifier берёт из BTF, а дополнительные свойства — из
флагов регистрации:
`BTF_ID_FLAGS(func, bpf_task_acquire, KF_ACQUIRE | KF_RCU | KF_RET_NULL)`.
`KF_ACQUIRE` значит «возвращает ссылку, которую программа обязана
отпустить» — verifier проследит, чтобы на всех путях был вызван
`bpf_task_release()`; `KF_RET_NULL` — результат надо проверить на
NULL. Kfuncs не являются стабильным ABI: они могут меняться вместе с
ядром, как любые внутренние функции.

### BTF и CO-RE

Программе трассировки нужны структуры ядра: прочитать `task->pid`,
`file->f_path.dentry->d_name`. Но смещение поля `pid` в
`task_struct` зависит от версии и конфигурации ядра. Раньше
инструменты вроде BCC компилировали программу на целевой машине,
используя заголовки установленного ядра, — это требовало компилятора
и заголовков на каждом сервере.

**BTF** (BPF Type Format) — компактное описание типов: структуры,
поля, смещения, прототипы функций. При сборке ядра утилита `pahole`
превращает отладочную информацию DWARF в BTF, и ядро отдаёт его в
`/sys/kernel/btf/vmlinux` (а для модулей — в
`/sys/kernel/btf/<модуль>`). Файл читается без привилегий:

```text
$ ls -l /sys/kernel/btf/vmlinux
-r--r--r-- 1 root root 7085600 Dec 25 12:00 /sys/kernel/btf/vmlinux
$ bpftool btf dump file /sys/kernel/btf/vmlinux format raw | grep -c '^\['
169426
$ bpftool btf dump file /sys/kernel/btf/vmlinux format raw > btf.txt
$ grep "STRUCT 'task_struct'" btf.txt
[156076] STRUCT 'task_struct' size=9920 vlen=272
$ awk "/STRUCT 'task_struct' size/{p=1} p&&/'(pid|tgid|comm)'/{print} \
      p&&/^\[/&&!/task_struct/{exit}" btf.txt
	'pid' type_id=141453 bits_offset=22400
	'tgid' type_id=141453 bits_offset=22432
	'comm' type_id=191 bits_offset=26752
$ grep "FUNC 'kernel_clone'" btf.txt
[128840] FUNC 'kernel_clone' type_id=70045 linkage=static
$ grep -A1 '^\[70045\] ' btf.txt
[70045] FUNC_PROTO '(anon)' ret_type_id=141453 vlen=1
	'args' type_id=5439
```

Семь мегабайт описывают 169 тысяч типов всего ядра. `task_struct` в
этом ядре занимает 9920 байт и содержит 272 поля; `pid` лежит по
смещению 22400 бит (2800 байт), `comm` — 3344 байта. Есть и прототипы
функций: `kernel_clone()` принимает один аргумент `args` и возвращает
тип 141453 (`pid_t`). Из этих данных verifier знает типы аргументов
`fentry`-программ и kfuncs, fprobe-события в tracefs понимают имена
аргументов, а `bpftool btf dump ... format c` порождает заголовок
`vmlinux.h` со всеми типами ядра — 167 тысяч строк, которые
заменяют программам eBPF заголовки ядра.

**CO-RE** (Compile Once — Run Everywhere) решает проблему смещений.
Компилятор Clang, собирая программу eBPF, записывает для каждого
обращения к полю структуры ядра не только смещение из `vmlinux.h`, но
и **relocation**: «здесь читается поле `pid` структуры
`task_struct`». Загрузчик libbpf перед `BPF_PROG_LOAD` открывает BTF
работающего ядра, находит там `task_struct.pid`, и если смещение
другое — исправляет `off` в инструкции. Это та же идея, что
relocations при компоновке (глава 4), только вместо адресов символов
— смещения полей, а «компоновщиком» служит libbpf на целевой машине.
Одна скомпилированная программа работает на ядрах разных версий без
компилятора и заголовков. Через CO-RE можно и проверить, существует
ли поле в этом ядре (`bpf_core_field_exists()`), и выбрать путь
выполнения в зависимости от версии.

## eBPF на практике

### Программа из инструкций: `bpfcount`

Обычно программы eBPF пишут на C, компилируют Clang в объектный файл
ELF с `-target bpf` и загружают библиотекой libbpf. Но вся эта
цепочка в конце сводится к нескольким вызовам `bpf()`, и наш пример
`bpfcount.c` делает их вручную, без компилятора и библиотек. Это
фильтр сокета, который считает принятые UDP-пакеты и байты по типу
пакета (`skb->pkt_type`: 0 — адресован этому хосту, 1 —
широковещательный и т. д.).

Сначала — map: массив из 8 элементов, ключ 4 байта, значение — два
64-битных счётчика:

```c
{{#include ../../examples/24-tracing/bpfcount.c:map}}
```

Затем — сама программа, 15 слотов инструкций:

```c
{{#include ../../examples/24-tracing/bpfcount.c:prog}}
```

Разберём её как код на ассемблере.

1. `r6 = r1` — контекст (указатель на `struct __sk_buff`, «витрину»
   `sk_buff` для программ) сохраняется в регистре, который переживёт
   вызов helper.
2. `r7 = skb->len`, `r8 = skb->pkt_type` — два поля контекста.
   Verifier проверит, что программе этого типа разрешено их читать и
   что доступ имеет правильный размер (4 байта).
3. `*(u32 *)(r10 - 4) = r8` — ключ кладётся на стек: helper получает
   **указатель** на ключ, а указатель на стек verifier проверить
   умеет.
4. `r2 = r10 - 4`, `r1 = map` — аргументы `bpf_map_lookup_elem(map,
   &key)`; `r0` — результат.
5. `if r0 == 0 goto +3` — обязательная проверка на NULL (ключ мог
   оказаться больше 7).
6. Два атомарных сложения в значение: пакетов +1, байт +`len`.
7. `r0 = r7; exit` — возвращаемое значение фильтра сокета — сколько
   байт пакета оставить; 0 означал бы «отбросить». Мы оставляем пакет
   целиком.

Загрузка:

```c
{{#include ../../examples/24-tracing/bpfcount.c:load}}
```

`license` нужна для helpers с `gpl_only`; `log_buf`, `log_size` и
`log_level` включают журнал verifier, который мы видели выше. Задаём
их только в режиме `--bad`: буфер журнала без `log_level` ядро
считает ошибкой и отвечает `EINVAL` (проверка
`bpf_verifier_log_attr_valid()` в `kernel/bpf/log.c`: «log buf without
log_level is meaningless»), а журнал успешной проверки нам не нужен.
`prog_name` —
имя, под которым программу покажут `bpftool` и `/proc/kallsyms`.
Подключение к сокету и отправка пакетов:

```c
{{#include ../../examples/24-tracing/bpfcount.c:attach}}
```

`SO_ATTACH_BPF` прикрепляет программу к сокету: теперь ядро
выполняет её над каждым пакетом, пришедшим на этот сокет, до
постановки в очередь приёма: `udp_queue_rcv_one_skb()` вызывает
`sk_filter_trim_cap()` (см. главу 21), та запускает программу и
обрезает пакет до возвращённой длины, но не короче заголовка UDP; при
результате 0 пакет отбрасывается. Пять датаграмм по 100 байт отправлены на
loopback, и программа отработала пять раз. Чтение счётчиков из
user space — команда `BPF_MAP_LOOKUP_ELEM`:

```c
{{#include ../../examples/24-tracing/bpfcount.c:lookup}}
```

В контейнере без `CAP_BPF` программа завершается уже на создании
map:

```text
$ build/bpfcount
BPF_MAP_CREATE: Operation not permitted
```

От root:

```text
# build/bpfcount
program loaded: 15 instructions, prog fd 4, map fd 3
PACKET_HOST packets: 5, bytes: 540
```

Пять пакетов по 108 байт: фильтр сокета UDP видит пакет начиная с
заголовка UDP (8 байт) — IP-заголовок к этому моменту уже снят, — плюс
100 байт данных.

### bpftool

`bpftool` — утилита из дерева ядра (`tools/bpf/bpftool`) для работы
с объектами eBPF. Она показывает всё, что загружено в систему, —
программы, maps, links, BTF, — и умеет дампить их содержимое:

```text
# bpftool prog list | tail -4
112: socket_filter  name count_udp  tag 2a1f6d0c8e3b5947  gpl
	loaded_at 2026-12-26T11:20:41+0000  uid 0
	xlated 176B  jited 125B  memlock 4096B  map_ids 23
	pids bpfcount(51210)
# bpftool map dump id 23 | head -3
key: 00 00 00 00  value: 05 00 00 00 00 00 00 00  1c 02 00 00 00 00 00 00
key: 01 00 00 00  value: 00 00 00 00 00 00 00 00  00 00 00 00 00 00 00 00
key: 02 00 00 00  value: 00 00 00 00 00 00 00 00  00 00 00 00 00 00 00 00
```

В элементе 0 (`PACKET_HOST`) — 5 пакетов и 0x21c = 540 байт. Ключи и
значения напечатаны байтами, потому что наша map создана без
описания типов. Программа, собранная Clang, передаёт ядру BTF своих
типов (`BPF_BTF_LOAD`) и указывает его при создании map, и тогда
`bpftool` печатает значения по полям, в JSON-подобном виде. Кроме того, `bpftool
feature probe` проверяет, какие типы программ, maps и helpers
поддерживает ядро, `bpftool gen skeleton` генерирует из объектного
файла заголовок C для загрузчика, а `bpftool link list` и `bpftool
perf list` показывают, к чему подключены программы.

### bpftrace: язык

Писать программы инструкциями неудобно, а цикл «C → Clang → libbpf →
загрузчик» долог для разового вопроса к системе. **bpftrace** —
язык высокого уровня в духе `awk` и DTrace, заточенный под
трассировку. Программа — набор **проб** с необязательным фильтром и
действием:

```text
probe[,probe...] /filter/ { action }
```

Пробы — точки подключения всех видов из этой главы:

| Проба | Механизм |
|-------|----------|
| `tracepoint:sched:sched_switch` | tracepoint (программа tracepoint) |
| `rawtracepoint:sched_switch` | raw tracepoint |
| `kprobe:vfs_read`, `kretprobe:vfs_read` | kprobe, kretprobe (`kprobe_multi` для шаблонов) |
| `fentry:vfs_read`, `fexit:vfs_read` | BPF trampoline, аргументы из BTF |
| `uprobe:/bin/bash:readline`, `uretprobe:...` | uprobe |
| `usdt:/path:provider:name` | USDT через uprobe |
| `profile:hz:99` | perf, `cpu-clock` на каждом CPU |
| `interval:s:1` | perf, таймер на одном CPU |
| `hardware:cache-misses:1000000` | perf, счётчик PMU |
| `BEGIN`, `END` | начало и конец работы bpftrace |

Внутри действия доступны встроенные переменные (`pid`, `tid`,
`comm`, `nsecs`, `cpu`, `kstack`, `ustack`, `args` — аргументы
tracepoint или функции по BTF, `retval`), функции (`printf()`,
`str()` для строк, `ksym()`) и **maps** — переменные с `@`. Map
`@x[key] = value` — это настоящая eBPF map (обычно `HASH` или
per-CPU), а функции агрегации `count()`, `sum()`, `avg()`, `hist()`,
`lhist()` выполняются в ядре. При завершении (Ctrl-C) bpftrace
читает maps и печатает их.

### Как bpftrace строит программу

bpftrace — компилятор. Он разбирает скрипт в синтаксическое дерево,
находит в BTF ядра типы аргументов и полей, порождает промежуточное
представление LLVM и компилирует его встроенным LLVM в байткод eBPF
— по программе на каждую пробу. Затем через libbpf создаёт maps,
загружает программы (verifier проверяет их, как любые другие) и
подключает: tracepoint и kprobe — через perf или links, fentry —
через BPF trampoline, `profile` — через `perf_event_open()` на каждом
CPU. Данные из ядра приходят двумя путями: результат `printf()` —
через кольцевой буфер (`RINGBUF`), который bpftrace постоянно читает,
а агрегаты — чтением maps в конце.

Посмотрим, во что превращается простой скрипт:

```text
# bpftrace -e 'tracepoint:syscalls:sys_enter_openat { @[comm] = count(); }' &
# bpftool prog list | grep -A2 tracepoint
131: tracepoint  name sys_enter_openat  tag 6b2d5e1a0c9f7743  gpl
	loaded_at 2026-12-26T11:42:07+0000  uid 0
	xlated 192B  jited 117B  memlock 4096B  map_ids 31
# bpftool map show id 31
31: percpu_hash  name AT_  flags 0x0
	key 16B  value 8B  max_entries 4096  memlock 1155520B
	btf_id 271
```

Map `@` стала `percpu_hash`: ключ — `comm` (16 байт), значение — 8-байтовый
счётчик на каждом CPU. `count()` в программе — это поиск по ключу и
`+= 1` без атомарных операций (каждый CPU пишет в свою копию), а
суммирование по CPU делает bpftrace при печати.

### Типичные однострочники

Кто открывает файлы — с именем процесса и файла:

```text
# bpftrace -e 'tracepoint:syscalls:sys_enter_openat { printf("%-16s %s\n", comm, str(args.filename)); }'
Attached 1 probe
systemd-journal  /proc/412/status
irqbalance       /proc/interrupts
irqbalance       /proc/stat
bash             /etc/hostname
^C
```

Распределение длительности `vfs_read()` в наносекундах — пара
kprobe/kretprobe и map, связывающая вход и выход по номеру потока:

```text
# bpftrace -e 'kprobe:vfs_read { @start[tid] = nsecs; }
    kretprobe:vfs_read /@start[tid]/ {
        @ns = hist(nsecs - @start[tid]); delete(@start[tid]); }'
Attached 2 probes
^C

@ns:
[256, 512)           187 |@@@@@@@                                             |
[512, 1K)           1312 |@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@|
[1K, 2K)             804 |@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@                     |
[2K, 4K)             211 |@@@@@@@@                                            |
[4K, 8K)              63 |@@                                                  |
[8K, 16K)             17 |                                                    |
[16K, 32K)             5 |                                                    |
[32K, 64K)             1 |                                                    |
[64K, 128K)            2 |                                                    |
```

Большинство чтений — из page cache, за 0,5–2 мкс; два чтения
длились больше 64 мкс — они, вероятно, ждали данных из канала или
с устройства.
Фильтр `/@start[tid]/` отбрасывает возвраты, вход в которые
случился до запуска bpftrace. Ни одно событие не покинуло ядро: в
user space пришла только гистограмма из 9 строк.

Профиль стеков ядра по всем CPU — 99 раз в секунду, агрегированный
в ядре:

```text
# bpftrace -e 'profile:hz:99 /pid != 0/ { @[kstack(3), comm] = count(); }'
```

Кто и с каким приоритетом вытесняет процессы — tracepoint
планировщика с фильтром по полям:

```text
# bpftrace -e 'tracepoint:sched:sched_switch /args.prev_state == 0/ {
      @preempted[args.prev_comm] = count(); }'
```

`prev_state == 0` (`TASK_RUNNING`) — задача ушла с CPU, хотя могла
работать дальше, то есть её вытеснили. Для функции ядра с BTF
удобнее `fentry`: аргументы доступны по именам, с типами, —
`fentry:vfs_read { @[str(args.file->f_path.dentry->d_name.name)] = count(); }`.

## Как выбрать инструмент

Механизмов много, и они пересекаются. Сведём их вместе.

| Вопрос | Механизм | Инструмент |
|--------|----------|------------|
| Какие функции ядра вызываются, в каком порядке, сколько длятся | ftrace function, function_graph | tracefs, `trace-cmd record -p function_graph` |
| Что происходит в известной точке подсистемы | tracepoint | tracefs `events/`, `trace-cmd -e`, `perf record -e`, bpftrace |
| Значения в произвольном месте функции ядра | kprobe, fprobe | `kprobe_events`, `perf probe`, bpftrace `kprobe:`/`fentry:` |
| Что делает программа в user space без пересборки | uprobe, USDT | `uprobe_events`, `perf probe -x`, bpftrace `uprobe:` |
| Где проходит время процессора | сэмплирование perf | `perf record`/`report`, bpftrace `profile:` |
| Почему код медленный на уровне процессора | счётчики PMU | `perf stat` |
| Распределения и агрегаты без потока событий | eBPF maps | bpftrace, программы на libbpf |
| Системные вызовы одного процесса | ptrace или tracepoints `syscalls` | `strace`; `perf trace` — без остановки процесса |

Общие правила, которые следуют из устройства механизмов:

- Начинать со статических точек: tracepoint стабилен, дёшев и
  снабжён осмысленными полями. Kprobe — когда нужной точки нет.
- Для функции ядра `fentry`/fprobe предпочтительнее kprobe: они
  работают через ftrace без исключений и знают типы аргументов.
- Фильтровать в ядре (фильтры событий, `set_ftrace_filter`, условия
  bpftrace), а не после: отброшенное ядром событие не занимает
  буфер.
- Агрегировать в ядре, если нужна статистика, а не
  последовательность: гистограмма в map вместо миллиона строк в
  буфере.
- Помнить о цене uprobe на часто вызываемой функции user space: каждое
  срабатывание — вход в ядро.

## Итоги

Наблюдение за ядром строится на одном приёме — выполнить свой код в
нужной точке чужого кода — и на трёх интерфейсах в user space: файлах
tracefs (ftrace), системном вызове `perf_event_open()` с отображаемым
в память буфером (perf_events) и системном вызове `bpf()` с maps
(eBPF). Точки бывают статическими — tracepoints и вызов `__fentry__`
в начале каждой функции, вставленные при сборке, — и динамическими —
kprobes и uprobes, которые записывают `int3` в работающий код. Доступ
ограничен: tracefs принадлежит root, perf проверяет
`perf_event_paranoid` (в upstream по умолчанию 2 — только свои
процессы и только user space; в Ubuntu 4 — ничего без `CAP_PERFMON`),
eBPF — `unprivileged_bpf_disabled` и `CAP_BPF`, а lockdown запрещает
чтение памяти ядра даже root.

Выключенная инструментация почти бесплатна, потому что это NOP в
машинном коде. Ядро собирается с `-pg -mfentry -mrecord-mcount`:
компилятор ставит `call __fentry__` в начало каждой функции и
записывает адреса вызовов в секцию `__mcount_loc`. При загрузке
`ftrace_init()` превращает все вызовы в пятибайтовую NOP (десятки
тысяч записей `dyn_ftrace` с адресом и флагами), а при включении
трассировки NOP переписывается в `call ftrace_caller` с проверкой
старых байтов. Правка работающего кода на SMP идёт через временный
`int3`: первый байт → `int3`, синхронизация CPU, хвост, синхронизация,
первый байт; обработчик `int3` эмулирует новую инструкцию.
Tracepoints используют static keys: `asm goto` с NOP, записи в
`__jump_table`, переключение NOP ↔ `jmp` тем же механизмом. Обработчики
вызываются через static call (прямой `call` вместо косвенного) под
SRCU.

ftrace управляется через tracefs (`/sys/kernel/tracing`). Трассировщик
function вызывает обработчик на входе функций из `set_ftrace_filter`;
`ftrace_caller` передаёт ему `ip` и `parent_ip`, клиенты описываются
`ftrace_ops` с хешами фильтров, при нескольких клиентах работает
`ftrace_ops_list_func()`, при одном — собственный trampoline.
function_graph ловит выход подменой адреса возврата на
`return_to_handler` и хранит настоящие адреса в теневом стеке задачи.
Записи идут в per-CPU кольцевой буфер из страниц без блокировок:
атомарное резервирование, 32-битный заголовок с дельтой времени,
обмен страницы читателя с головой кольца; по умолчанию старое
перезаписывается. Читают через `trace` (неразрушающее чтение; с 5.10
запись при этом не останавливается, если не включена опция
`pause-on-trace`), `trace_pipe` (потребляющее чтение) и
`trace_pipe_raw` (двоичные страницы, через `splice()` — так работает
trace-cmd, который сохраняет страницы и форматы событий в
`trace.dat`).

Tracepoint — вызов `trace_<имя>()`, за которым `struct tracepoint` со
static key, static call и RCU-массивом обработчиков. Макрос
`TRACE_EVENT` описывает прототип, структуру записи, её заполнение и
печать; заголовок включается многократно, и каждая стадия порождает
свою часть (структуру, печать, описание полей для файла `format`,
функцию записи). Событие в tracefs имеет файлы `enable`, `format`,
`filter`, `trigger`; фильтр отбрасывает записи в ядре, trigger `hist`
агрегирует их в хеш-таблицу. Системные вызовы трассируются через
`raw_syscalls` с метаданными `SYSCALL_DEFINE`, и в 7.0 события входа
копируют строки из user space. Через `kprobe_events`, `uprobe_events`
и `dynamic_events` создаются динамические события с
fetch-аргументами.

perf_events создаёт события вызовом `perf_event_open(attr, pid, cpu,
group_fd, flags)`; каждое событие принадлежит PMU (`struct pmu` с
`add`/`del`/`start`/`stop`/`read`): аппаратному (счётчики MSR
процессора), программному (`perf_sw_event()` в коде ядра, hrtimer для
`cpu-clock`), tracepoint, kprobe, uprobe. Подсчёт накапливает значения
(`perf stat`), группа гарантирует одновременный подсчёт, при нехватке
счётчиков ядро мультиплексирует группы раз в 1 мс и сообщает
`time_enabled`/`time_running`. Сэмплирование ставит счётчик в −N;
переполнение вызывает NMI, `x86_pmu_handle_irq()` находит счётчик,
перезаряжает его и вызывает `perf_event_overflow()`, которая пишет
сэмпл (ip, PID, время, стек) в кольцевой буфер `mmap()` с протоколом
`data_head`/`data_tail`. `perf record` пишет сэмплы и
`PERF_RECORD_MMAP2` в `perf.data`, `perf report` превращает адреса в
функции; стеки — по frame pointer, DWARF или LBR, а в 7.0 стек user
space можно раскрутить отложенно, перед возвратом задачи в user space
(запись `PERF_RECORD_CALLCHAIN_DEFERRED`).

Kprobe ставит `int3` на инструкцию ядра (`arch_arm_kprobe()`),
обработчик `kprobe_int3_handler()` находит kprobe по `ip − 1`, вызывает
`pre_handler` и выполняет вытесненную инструкцию — эмулирует её
(переходы, вызовы) или выполняет копию в слоте, за которой стоит
второй `int3`. Оптимизированная kprobe заменяет `int3` переходом в
detour buffer, если ни одна инструкция функции не прыгает в затираемые
байты. Kprobe на входе функции работает через ftrace без исключений.
Kretprobe и function_graph подменяют адрес возврата (rethook, теневой
стек); fprobe — лёгкий интерфейс входа и выхода для множества функций
на основе fgraph. Код kprobes, обработчиков исключений и входа в ядро
защищён `NOKPROBE_SYMBOL` и blacklist.

Uprobe задаётся парой (inode, смещение в файле) и ставится во все
процессы, отобразившие файл, через COW-копию страницы кода. `int3` в
user space ставит задаче `TIF_UPROBE`, работа идёт в
`uprobe_notify_resume()` на пути в user space: обработчики, затем
эмуляция или выполнение копии инструкции в XOL-странице `[uprobes]`
с пошаговым флагом. Uretprobe возвращается через системный вызов
`uretprobe`, а в 7.0 точки на десятибайтовых NOP оптимизируются в
вызов trampoline с системным вызовом `uprobe`. Отладчик на `ptrace`
делает то же через сигналы и переключения процессов — на порядки
дороже.

eBPF — виртуальная машина с 11 регистрами, отображёнными на регистры
x86-64, и стеком 512 байт. `bpf()` создаёт объекты (программы, maps,
links, BTF) с fd. Verifier символически выполняет программу по всем
путям, отслеживая типы и диапазоны регистров (вплоть до
`map_value_or_null`), отсекая повторяющиеся состояния, с лимитом
в миллион инструкций; затем переписывает доступы к контексту и
встраивает простые helpers, а JIT порождает машинный код (в Ubuntu
интерпретатора нет). Maps (hash, array, per-CPU, ringbuf, stack trace
…) хранят состояние и связывают программу с user space. Тип программы
определяет контекст и доступные helpers; трассировке служат kprobe,
tracepoint, raw/tp_btf, fentry/fexit через BPF trampoline и
perf_event. Helpers — стабильный ABI с прототипами для verifier,
kfuncs — функции ядра с типами из BTF. BTF ядра в
`/sys/kernel/btf/vmlinux` описывает все типы, и CO-RE позволяет одной
программе работать на разных ядрах: libbpf исправляет смещения полей
при загрузке. bpftrace компилирует скрипты через LLVM в такие
программы и агрегирует данные в maps.

## Вопросы для самопроверки

1. Почему вызов `__fentry__` вставляется до пролога функции, а не
   после, как старый `mcount`? Что от этого выигрывает обработчик
   function_graph?
2. Зачем компилятору записывать адреса вызовов в `__mcount_loc`, если
   ядро может само найти инструкции `call __fentry__` в своём коде?
3. Что произошло бы, если бы ядро включало трассировку, просто
   записывая пять новых байт поверх NOP на работающей SMP-системе?
   Как три шага с `int3` устраняют проблему?
4. Почему ftrace проверяет текущие байты перед каждой правкой
   (`ftrace_verify_code()`), и что ядро делает, если проверка не
   прошла?
5. Чем выключенный tracepoint дешевле обычного `if (enabled)`?
   Почему ветка записи события оказывается за концом функции?
6. В каком порядке `tracepoint_add_func()` устанавливает static call,
   массив обработчиков и static key, и что сломалось бы при другом
   порядке?
7. Почему запись события `sched_switch` хранит копии `comm` и `pid`, а
   не указатели на `task_struct`?
8. Как function_graph узнаёт длительность функции, если компилятор не
   вставляет инструментацию на выходе? Что должен учитывать
   раскрутчик стека, когда function_graph включён?
9. Почему кольцевой буфер ftrace сделан per-CPU, и как читатель
   получает страницу, не мешая писателю?
10. Чем отличается чтение `trace` от чтения `trace_pipe`? Какой файл
    выбрать для длительного наблюдения и почему?
11. Почему в группе perf отношение `instructions/cycles` точнее, чем у
    двух независимых событий? Что означает `time_running <
    time_enabled`?
12. Почему прерывание переполнения счётчика на x86 доставляется как
    NMI? Какой код был бы невидим профилировщику, будь это обычное
    прерывание?
13. Какие барьеры памяти нужны читателю кольцевого буфера perf и что
    случится без них?
14. Kprobe не может временно вернуть исходный байт, выполнить
    инструкцию и снова поставить `int3`, а отладчик на `ptrace` так
    делает. Почему ядру это запрещено, а отладчику (почти) сходит с
    рук?
15. Почему kprobe на первой инструкции функции не использует `int3`?
    Что видит `pre_handler` в `regs->ip` в этом случае и почему?
16. Почему uprobe задаётся смещением в файле, а не виртуальным адресом?
    Почему запись `int3` не меняет файл на диске?
17. Почему основная обработка uprobe происходит в
    `uprobe_notify_resume()`, а не в обработчике исключения #BP?
18. Как verifier узнаёт, что после `bpf_map_lookup_elem()` нужна
    проверка на NULL, и почему в 7.0 для массива с константным
    ключом её можно опустить?
19. Чем программа `fentry` выгоднее программы kprobe на входе той же
    функции?
20. Какую проблему решает CO-RE и почему для этого нужен BTF именно
    работающего ядра, а не ядра, на котором программу компилировали?

## Лабораторные работы

### Лабораторная работа 1. Динамический ftrace своими руками

**Цель.** Увидеть на машинном коде весь жизненный цикл точки ftrace —
вызов `__fentry__` после компиляции, NOP после «загрузки», вызов
обработчика после включения — и понять, как трассировщики function и
function_graph получают вход, выход и вызывающую функцию.

**Шаги.**

1. Соберите примеры главы и найдите в объектном файле вызовы
   `__fentry__` и таблицу `__mcount_loc`:

   ```text
   $ cd examples/24-tracing && make
   $ objdump -dr --no-show-raw-insn build/minift.o | grep -B2 __fentry__
   $ readelf -rW build/minift.o | grep -A4 rela__mcount_loc
   ```

2. Посмотрите на те же места в готовой программе и проверьте, что
   смещение в `call` указывает на `__fentry__`:

   ```text
   $ nm build/minift | grep -E ' T (leaf|middle|work|__fentry__|ft_caller)$'
   $ objdump -d --no-show-raw-insn build/minift | awk '/<work>:/,/^$/' | head -3
   ```

3. Запустите модель трассировщика function со всеми функциями и с
   фильтром, затем function_graph:

   ```text
   $ build/minift
   $ build/minift 'l*'
   $ build/minift -g
   $ build/minift -g middle
   ```

4. Прочитайте в `ft_tramp.S`, как `ft_caller` вычисляет `ip` и
   `parent_ip`, и найдите те же вычисления в `ftrace_caller`
   (`arch/x86/kernel/ftrace_64.S`, макрос `save_mcount_regs`).
5. На машине с root повторите эксперимент с настоящим ftrace:

   ```text
   # cd /sys/kernel/tracing
   # echo 'vfs_read' > set_ftrace_filter
   # cat enabled_functions
   # echo function > current_tracer
   # cat enabled_functions
   # echo nop > current_tracer
   ```

**Ожидаемый результат.** В объектном файле у каждой инструментированной
функции после `endbr64` стоит `call` с relocation на `__fentry__`, а в
`__mcount_loc` — по relocation на каждый такой вызов:

```text
$ nm build/minift | grep -E ' T (leaf|middle|work|__fentry__|ft_caller)$'
0000000000401d09 T __fentry__
0000000000401d0a T ft_caller
0000000000401c80 T leaf
0000000000401c90 T middle
0000000000401cc0 T work
$ objdump -d --no-show-raw-insn build/minift | awk '/<work>:/,/^$/' | head -3
0000000000401cc0 <work>:
  401cc0:	endbr64
  401cc4:	call   401d09 <__fentry__>
```

Адрес следующей инструкции 0x401cc9 плюс смещение 0x40 из байтов
`e8 40 00 00 00` даёт 0x401d09 — `__fentry__`. С фильтром `middle` в
режиме графа:

```text
$ build/minift -g middle
compiled  middle+0x4: e8 70 00 00 00  (call __fentry__)
mcount records: 3, converted to NOP: 3
boot      middle+0x4: 0f 1f 44 00 00  (nop)
enabled: 1
enabled   middle+0x4: e8 71 00 00 00  (call ft_caller)
disabled: 1
work(2) = 16, 4 events:
    1.467 us  | middle(); /* = 5 */
    1.397 us  | middle(); /* = 11 */
```

Включена одна точка из трёх, остальные две остались NOP — так же
`set_ftrace_filter` в ядре меняет только выбранные функции. `middle()`
напечатана одной строкой: вызовы `leaf()` внутри неё не трассируются,
и граф видит только то, что включено. В настоящем ftrace
`enabled_functions` пуст до включения трассировщика и содержит
`vfs_read` после — с числом ссылок и, если подключено несколько
клиентов, адресом trampoline.

**Задания со звёздочкой.**

- Добавьте в `minift` подсчёт вызовов на каждую функцию (аналог
  `function_profile_enabled` и `trace_stat/function0`) без записи
  событий в буфер. Как изменится длительность в графе?
- Сделайте `work()` рекурсивной глубиной 100 и уменьшите `ret_stack`
  до 64 записей. Что произойдёт? Как ядро защищается от переполнения
  теневого стека (найдите в `kernel/trace/fgraph.c`, что делает
  `function_graph_enter_regs()` при нехватке места)?
- Модель правит код в однопоточной программе. Запустите `work()` в
  двух потоках и включайте/выключайте трассировку в цикле из третьего.
  Что может пойти не так, и как бы вы применили протокол с `int3`
  (подсказка: обработчик `SIGTRAP` может изменить `rip` в
  `ucontext`)?

### Лабораторная работа 2. Точка останова: от ptrace к uprobes

**Цель.** Разобраться, как точка останова ставится в код процесса, как
выполняется вытесненная инструкция и почему uprobe дешевле отладчика.

**Шаги.**

1. Найдите смещение функции `step()` в файле и убедитесь, что оно
   совпадает с виртуальным адресом в сегменте кода:

   ```text
   $ nm build/target | grep ' T step'
   $ readelf -lW build/target | grep LOAD
   $ objdump -d build/target | awk '/<step>:/,/^$/'
   ```

2. Запустите трассировщик на `ptrace`:

   ```text
   $ build/bptrace 0x$(nm build/target | awk '$3 == "step" { print $1 }') build/target
   ```

3. Посмотрите, сколько системных вызовов делает трассировщик на одно
   срабатывание:

   ```text
   $ strace -c -o /tmp/bp.txt build/bptrace 0x1190 build/target > /dev/null
   $ head -6 /tmp/bp.txt
   ```

4. На машине с root поставьте uprobe на `step()`, запустите `target` и
   прочитайте события; затем поставьте uretprobe на функцию `readline`
   самого bash через `perf probe`, нажмите Enter в этом shell и
   найдите в его отображениях страницу XOL (trampoline uretprobe живёт
   в ней):

   ```text
   # cd /sys/kernel/tracing
   # echo "p:step $OLDPWD/build/target:0x1190 i=%di:s32" > uprobe_events
   # echo 1 > events/uprobes/enable
   # $OLDPWD/build/target; cat trace
   # echo 0 > events/uprobes/enable; echo > uprobe_events
   # perf probe -x /bin/bash readline%return
   # perf record -e probe_bash:readline__return -p $$ -o /tmp/rl.data &
   # grep uprobes /proc/$$/maps
   ```

**Ожидаемый результат.** Смещение в файле и адрес совпадают (0x1190),
потому что сегмент `R E` лежит со смещения 0x1000 по адресу 0x1000.
Первые байты `step()` — `f3 0f 1e fa` (`endbr64`), и трассировщик
сообщает исходный байт 0xf3. Пять срабатываний с `rdi` от 0 до 4:

```text
hit 1: rip=0x59f7f47c6190 rdi=0
...
hit 5: rip=0x59f7f47c6190 rdi=4
target exited with 0, 5 hits
```

`strace -c` считает системные вызовы самого трассировщика:

```text
$ head -6 /tmp/bp.txt
% time     seconds  usecs/call     calls    errors syscall
------ ----------- ----------- --------- --------- ----------------
 38.24    0.000496          41        12           wait4
 20.35    0.000264         264         1           execve
 13.72    0.000178           4        39           ptrace
  6.63    0.000086          86         1           clone
```

39 вызовов `ptrace` и 12 `wait4` на 5 срабатываний: на каждое —
`GETREGS`, `POKETEXT`, `SETREGS`, `SINGLESTEP`, `PEEKTEXT`, `POKETEXT`,
`CONT` и два ожидания остановки, плюс несколько вызовов на запуск и
завершение. Каждый `wait4` — это переключение между процессами. С
uprobe события приходят в буфер ftrace без единого переключения, а
в отображениях процесса, где uprobe уже срабатывала, появляется
строка `[uprobes]` — страница XOL.

**Задания со звёздочкой.**

- Измените `bptrace` так, чтобы он ставил точку на **вторую**
  инструкцию `step()` (смещение после `endbr64`). Что меняется при
  выполнении вытесненной инструкции, если она зависит от `rip`?
- Вызовите `step()` миллион раз и сравните время работы `target` без
  трассировки, под `bptrace` и (на машине с root) с uprobe. Во сколько
  раз отличается цена одного срабатывания?
- Найдите в `kernel/events/uprobes.c`, где ядро выделяет слот XOL для
  потока и что происходит, если в процессе одновременно срабатывают
  точки в сотне потоков.

### Лабораторная работа 3. Счётчики и сэмплы perf

**Цель.** Научиться открывать события perf напрямую, читать группы
счётчиков и кольцевой буфер сэмплов и связать это с выводом `perf
stat` и `perf record`.

**Шаги.**

1. Проверьте настройки доступа и PMU:

   ```text
   $ cat /proc/sys/kernel/perf_event_paranoid
   $ ls /sys/bus/event_source/devices/
   $ cat /sys/bus/event_source/devices/cpu/events/instructions
   ```

   Если `perf_event_paranoid` равен 4, на своей машине понизьте его до
   2 (`sudo sysctl kernel.perf_event_paranoid=2`) — программам
   лабораторной достаточно этого уровня.
2. Запустите `perfcount` и `perfsample` от обычного пользователя:

   ```text
   $ build/perfcount
   $ build/perfsample
   ```

3. Сравните с `perf stat` и `perf record` на тех же программах:

   ```text
   $ perf stat -e cycles,instructions,cache-misses,page-faults build/perfcount > /dev/null
   $ perf record -F 1000 -o /tmp/perf.data build/perfsample
   $ perf report -i /tmp/perf.data --stdio | head -20
   ```

4. Откройте больше аппаратных событий, чем есть счётчиков, и
   посмотрите на мультиплексирование:

   ```text
   $ perf stat -e cycles,instructions,branches,branch-misses,cache-references,cache-misses,\
   stalled-cycles-frontend build/perfcount > /dev/null
   ```

**Ожидаемый результат.** `perfcount` показывает 16 384 page fault при
заполнении 64 МиБ, IPC около 2,5 при последовательном и около 0,1
при случайном обходе массива, и «hw group ran 100%». При уровне 4
программы завершаются с кодом 77 и сообщением «Permission denied»
(или «Operation not permitted» в контейнере, где `perf_event_open`
запрещает seccomp). `perfsample` находит около 75% сэмплов в `hot()`
и около 25% в `cold()`; `perf report` показывает то же соотношение.
При семи аппаратных событиях `perf stat` выведет рядом с некоторыми
процент меньше 100 — доля времени, когда событие стояло на счётчике, —
и значения будут масштабированы.

**Задания со звёздочкой.**

- Добавьте в `perfsample` `PERF_SAMPLE_CALLCHAIN` и выведите для
  каждого сэмпла цепочку вызовов. Пересоберите программу с
  `-fno-omit-frame-pointer` и без него — как меняется цепочка?
- Замените в `perfsample` событие тактов на `PERF_COUNT_SW_CPU_CLOCK`.
  Изменится ли распределение? Чем аппаратное событие лучше таймера при
  профилировании кода с запрещёнными прерываниями?
- Прочитайте в `perfcount` счётчик без системного вызова, инструкцией
  `rdpmc` (поля `index` и `offset` в `perf_event_mmap_page`, см.
  комментарий в `include/uapi/linux/perf_event.h`). Во сколько раз это
  быстрее `read()`?

### Лабораторная работа 4. eBPF вручную и через bpftrace

**Цель.** Пройти путь программы eBPF от инструкций до машинного кода,
увидеть работу verifier и сравнить ручную программу с bpftrace.

**Шаги.**

1. Посмотрите BTF ядра без привилегий:

   ```text
   $ bpftool btf dump file /sys/kernel/btf/vmlinux format raw | grep "STRUCT 'task_struct'"
   $ bpftool btf dump file /sys/kernel/btf/vmlinux format c | grep -A3 '^struct pid_namespace {'
   ```

2. Запустите `bpfcount` от обычного пользователя и от root, затем
   вариант с ошибкой:

   ```text
   $ build/bpfcount
   # build/bpfcount
   # build/bpfcount --bad
   ```

3. Оставьте программу загруженной и рассмотрите её:

   ```text
   # build/bpfcount --hold &
   # bpftool prog show name count_udp
   # bpftool prog dump xlated name count_udp
   # bpftool prog dump jited name count_udp
   # bpftool map dump id <map_ids из prog show> | head -3
   ```

4. Решите ту же задачу — подсчёт принятых UDP-датаграмм — через
   bpftrace на tracepoint или kprobe и посмотрите, какие программы и
   maps он создал:

   ```text
   # bpftrace -e 'kprobe:udp_queue_rcv_one_skb { @[comm] = count(); }' &
   # bpftool prog list | tail -3
   # bpftool map list | tail -3
   ```

**Ожидаемый результат.** BTF читается без root: `task_struct` в этом
ядре — 9920 байт и 272 поля. Без привилегий `bpfcount` получает
`EPERM` уже на `BPF_MAP_CREATE`; при `unprivileged_bpf_disabled` = 0
ядро разрешает обычному пользователю массивы и фильтры сокетов, и
программа отработала бы и без root. От root — 5 пакетов и 540 байт. `--bad` даёт журнал
verifier, заканчивающийся строкой `R0 invalid mem access
'map_value_or_null'`. В `xlated` видно переписанное обращение к
`skb->len` (смещение 112 в `struct sk_buff`) и встроенный поиск в
массиве; в `jited` — регистры `rbx`, `r13`, `r14` вместо `r6`–`r8`.
bpftrace создаёт программу типа kprobe и map `percpu_hash`.

**Задания со звёздочкой.**

- Замените в `bpfcount` ключ на константу 0 и уберите проверку на
  NULL. Примет ли verifier программу? Найдите в `verifier.c`
  объяснение (`can_elide_value_nullness()`), затем замените тип map на
  `BPF_MAP_TYPE_HASH` и проверьте снова.
- Добавьте в программу цикл `for (i = 0; i < 4; i++)` (переход назад)
  и посмотрите, как меняется строка `processed N insns` в журнале
  verifier. При каком числе итераций verifier начнёт отказывать?
- Перепишите `bpfcount` с map `BPF_MAP_TYPE_PERCPU_ARRAY` без
  атомарных операций. Как теперь выглядит значение, которое
  возвращает `BPF_MAP_LOOKUP_ELEM`?
