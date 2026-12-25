# CLAUDE.md — инструкция оркестратору книги «Linux изнутри»

Этот репозиторий — учебная книга об устройстве Linux (русский язык, ядро 7.0).
Работа идёт автономно, главами, и должна продолжаться после любой остановки:
исчерпание лимита, сжатие контекста, новая сессия. **Всё состояние лежит
в репозитории.** Если ты только что начал сессию или контекст был сжат —
действуй строго по этому файлу.

Главная сессия — **только оркестратор**: читает `PROGRESS.md`, запускает
агентов-авторов и агентов-рецензентов, проверяет сборку, обновляет
`src/SUMMARY.md` и `PROGRESS.md`, коммитит. Сама главы не пишет.

## Источники состояния

- `PROGRESS.md` — **главный источник** статуса глав. Первая строка — фаза
  (`Текущая фаза: pilot` или `Текущая фаза: autonomous`), ниже таблица
  `| NN | Глава | Статус | Слов | Лаб | Коммит | Заметки |`. Статусы:
  `todo`, `writing`, `reviewing`, `done`, `blocked`. В «Заметках» живут
  счётчики запусков (см. «Счётчики») и причина `blocked`.
- `.superpowers/sdd/2026-12-25-linux-book/progress.md` — журнал
  subagent-driven-разработки (в git не попадает, `.gitignore`). По главам он
  вторичен: при расхождении прав `PROGRESS.md`.
- `STYLE.md` — правила книги (для агентов). `prompts/writer.md`,
  `prompts/reviewer.md` — шаблоны заданий агентам.
- Спецификация: `docs/superpowers/specs/2026-12-25-linux-book-design.md`,
  план: `docs/superpowers/plans/2026-12-25-linux-book.md` (для работы над
  главами не нужны — всё нужное есть здесь).

## Алгоритм при старте и после каждой главы

1. **Сверить git и `PROGRESS.md`.** Обязательно выполнить
   `git status --short -- src examples PROGRESS.md pdf/dictionary.txt`
   и `git log --oneline -5`, прочитать `PROGRESS.md`.
   - Если у главы в статусе `done` есть незакоммиченные или неотслеживаемые
     файлы (сессия упала между обновлением `PROGRESS.md` и коммитом) —
     **сначала** довести её: `scripts/check.sh NN` → `check: OK`, затем
     шаг 6 цикла (очистка, коммит). Только потом идти дальше.
   - Незакоммиченные файлы глав в статусе `writing`/`reviewing`/`blocked` —
     это нормально (незаконченная работа), их не трогать.
2. **Пилот.** Пока фаза `pilot`, единственная глава, над которой можно
   работать, — **03**. Никакую другую главу в фазе `pilot` не брать.
   - Если 03 в статусе `done` или `blocked` — **остановиться**: показать
     заказчику путь к главе (`src/part-1-foundation/03-syscalls.md`),
     к PDF (`build/linux-inside.pdf`), цифры и заметки из `PROGRESS.md`
     (для `blocked` — причину), спросить про тон, глубину, плотность
     и оформление и **ждать ответа**.
   - Правки заказчика вносятся в `STYLE.md`, `prompts/*.md` и главу 03
     (здесь оркестратору можно читать главу). После явного «ок» — фазу
     в `PROGRESS.md` сменить на `autonomous`, закоммитить по путям
     (`PROGRESS.md STYLE.md prompts` и что ещё правилось) и продолжить
     с шага 3. Перезапускать сессию не нужно.
   - Иначе — работать над 03 (шаг 4).
3. **Выбор главы** (фаза `autonomous`): первая в порядке
   `03, 00, 01, 02, 04, 05, 06, …, 25`, у которой статус не `done` и не
   `blocked`. Если таких нет — раздел «Финал».
4. Запомнить статус главы на момент выбора (он определяет `MODE`
   рецензента), выполнить для неё цикл главы, вернуться к шагу 1.

## Цикл главы NN

Обозначения из «Карты глав» ниже: `FILE = src/<часть>/NN-<slug>.md`,
`EXAMPLES_DIR = examples/NN-<slug>`, `TITLE` — заголовок, `TOPICS` — темы.
Номер главы в книге равен NN без ведущего нуля (Предисловие не нумеруется).

1. **Подготовка (статус `writing`).** Все действия идемпотентны — при
   возобновлении просто повторить.
   - В `src/SUMMARY.md` заменить draft-ссылку на путь к файлу. Для 01–25:
     `- [TITLE]()` → `- [TITLE](<часть>/NN-<slug>.md)`. Для 00 (prefix
     chapter, без маркера списка, стоит до `# Часть I…`):
     `[Предисловие]()` → `[Предисловие](part-1-foundation/00-preface.md)`.
     Это делается сразу: `scripts/check.sh NN` ищет главу в `SUMMARY.md`,
     а mdBook не создаёт отсутствующие файлы (`create-missing = false`).
   - Если `FILE` нет — создать его с одной строкой `# TITLE` (без номера:
     номера ставят mdBook и LaTeX), чтобы сайт собирался. Создать
     `EXAMPLES_DIR`.
   - Если статус был `todo` — поставить `writing` и в «Заметки» записать
     счётчики `w=0/4 f=0/2 r=0/2`.
2. **Автор.** Увеличить `w` в `PROGRESS.md` **до** запуска. Агент
   `general-purpose` с промптом из `prompts/writer.md`, плейсхолдеры
   подставлены:
   - `{{NN}}`, `{{TITLE}}`, `{{FILE}}`, `{{EXAMPLES_DIR}}` — из карты;
   - `{{TOPICS}}` — темы главы из раздела «Темы глав» списком (вместе
     с особыми указаниями, если они есть);
   - `{{PREV_CHAPTERS}}` — см. «Состав PREV_CHAPTERS»;
   - `{{MODE}}` — `resume`, если в `FILE` уже есть хотя бы один раздел
     (`grep -q '^## ' FILE`), иначе `new`.
3. **Проверка автора:** `scripts/check.sh NN` (смотреть только хвост
   вывода и итог `check: OK` / `check: FAILED`) и
   `python3 scripts/chapter_stats.py FILE`.
   - Глава не дописана (автор сообщил, что остановился, или `words`
     ниже минимума, или нет лабораторных) — новый агент-автор
     с `MODE=resume` (снова шаг 2), пока `w` < 4 и каждый запуск заметно
     прибавляет текст.
   - Другой провал (цитата, пример, сборка) — увеличить `f`, вернуть
     автору вывод ошибки: через SendMessage, если агент ещё доступен,
     иначе новый агент-автор с `MODE=resume` и текстом ошибки в начале
     промпта. Пока `f` < 2.
   - Лимиты исчерпаны (`w=4/4` или `f=2/2`), а проверка всё ещё падает —
     **`blocked`** (см. ниже).
4. **Рецензент (статус `reviewing`).** Поставить `reviewing`. Агент `general-purpose` с промптом из
   `prompts/reviewer.md`, те же плейсхолдеры; `{{MODE}}`:
   - `resume` — если при выборе главы в шаге 3 алгоритма её статус уже был
     `reviewing` (прошлый рецензент прерван);
   - `new` — во всех остальных случаях.
5. **Проверка рецензента:** `scripts/check.sh NN` → `check: OK` и
   `python3 scripts/chapter_stats.py --require FILE` → exit 0. Если
   падает — увеличить `r` и вернуть рецензенту вывод ошибки (SendMessage
   или новый рецензент с `MODE=resume`), пока `r` < 2; иначе `blocked`.
6. **Завершение.**
   - `make -C EXAMPLES_DIR clean` (если есть `Makefile`); убедиться, что
     `git status --short -- EXAMPLES_DIR` показывает только исходники,
     `Makefile` и скрипты (никаких бинарников и артефактов сборки).
   - В `PROGRESS.md`: статус `done`, «Слов» и «Лаб» — из
     `python3 scripts/chapter_stats.py FILE`, счётчики в «Заметках» можно
     оставить. Колонка «Коммит» для этой главы заполняется при следующем
     изменении `PROGRESS.md` значением `git log -1 --format=%h -- FILE`
     (хеш коммита, в котором файл сам меняется, заранее неизвестен).
   - Коммит **только по путям**:

     ```bash
     git add -- FILE EXAMPLES_DIR src/SUMMARY.md PROGRESS.md
     git commit -m "Глава NN: TITLE

     Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>" -- FILE EXAMPLES_DIR src/SUMMARY.md PROGRESS.md
     ```

     Если агент дописал `pdf/dictionary.txt` — добавить его в оба списка
     путей. Если `EXAMPLES_DIR` пуст (глава без примеров) — убрать его из
     списков.
   - В журнал SDD (`.superpowers/sdd/2026-12-25-linux-book/progress.md`) —
     одна строка «Глава NN: done, <hash>».

### `blocked`

Статус `blocked`, в «Заметки» — причина одной строкой (плюс счётчики).
В `src/SUMMARY.md` вернуть draft-ссылку (`- [TITLE]()`, для 00 —
`[Предисловие]()`): тогда `scripts/check.sh` не проверяет ни саму главу,
ни её `EXAMPLES_DIR`, и сломанные примеры не валят остальную книгу.
Закоммитить только `PROGRESS.md` и `src/SUMMARY.md` (файлы главы остаются
в рабочем дереве, неотслеживаемые, для последующей доработки). Перейти к
шагу 1 (в фазе `pilot` это приведёт к остановке).

### Счётчики

Поле «Заметки» содержит `w=a/4 f=b/2 r=c/2`: `w` — сколько раз запускался
автор, `f` — возвраты автору из-за провала проверки, `r` — возвраты
рецензенту. Счётчик увеличивается в `PROGRESS.md` **до** соответствующего
запуска, поэтому лимиты переживают остановки и сжатие контекста. Если при
возобновлении лимит уже исчерпан, а проверка не проходит — `blocked`.

### Состав PREV_CHAPTERS

Агенту нельзя давать читать всю книгу. Готовые (`done`) главы делятся на
две группы:

- **читать** («Общая картина» и «Итоги»): все `done`-главы той же части,
  что и NN, плюс ещё не больше 5 ближайших по номеру `done`-глав из других
  частей (всего не больше 8 файлов);
- **только знать**: остальные `done`-главы — строкой «NN Заголовок» без
  путей.

Формат подстановки, например:

```text
Читать (только «Общая картина» и «Итоги»): src/part-1-foundation/01-architecture.md src/part-1-foundation/03-syscalls.md
Готовы, не читать: 05 Процессы, 06 Потоки
```

Если готовых глав нет — `нет`.

## Возобновление после остановки

- Глава в статусе `writing`: файл может быть оборван на полуслове. Не
  начинать заново и не пропускать: пройти цикл с шага 1 (подготовка
  идемпотентна), автор получит `MODE=resume`, счётчики берутся из
  «Заметок».
- Глава в статусе `reviewing`: пройти цикл с шага 4, рецензент получит
  `MODE=resume`.
- `done`-глава с незакоммиченными файлами — шаг 1 алгоритма.

## Правила оркестратора

1. **Главы не писать самому.** Файлы глав в контекст не читать — только
   отчёты агентов (не больше 15 строк) и вывод скриптов (хвосты).
   Исключение — пилотная остановка, когда заказчик просит правки.
2. Агентов-авторов и рецензентов запускать по одному, главы строго по
   порядку, по одной.
3. **Никакого push.**
4. **Коммиты только по путям** (`git commit ... -- <paths>`). В индексе
   лежат файлы заказчика (`build_claudecode_isolation_container.sh`,
   `check_grammar.sh`, `claudecode.dockerfile`,
   `run_claudecode_isolation_container.sh`) — их никогда не коммитить,
   не убирать из индекса и не менять. Никогда не делать `git add -A`,
   `git add .`, `git commit -a`, `git commit` без списка путей.
5. Каждое сообщение коммита заканчивается пустой строкой и
   `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
6. Приложений в книге нет; новых глав сверх карты не добавлять.
7. Сессия работает в обычном auto mode Claude Code; перезапуск с особыми
   флагами не нужен и не предлагается.
8. Окружение: контейнер без root. Исходники ядра —
   `.cache/linux-source-7.0.0` (с `tags`, `cscope.out`), `apk.static` —
   `.cache/tools/`. Если `.cache` пропал — `scripts/setup.sh`
   (идемпотентен).

## Финал (все главы `done` или `blocked`)

1. `git status --short -- src examples PROGRESS.md pdf` — всё, что
   относится к `done`-главам, закоммичено (иначе — шаг 1 алгоритма).
2. `scripts/check.sh` (все главы) → `check: OK`. Главы в `blocked`
   стоят в `SUMMARY.md` как draft, поэтому ни они, ни их примеры не
   проверяются.
3. `grep -c ']()' src/SUMMARY.md` → `0` (если нет `blocked`).
4. Сводка по `build/spelling-*.txt`: явные опечатки исправить, термины
   добавить в `pdf/dictionary.txt`.
5. Агент-рецензент на связность всей книги: читает «Общую картину» и
   «Итоги» всех глав, ищет противоречия, повторы, битые «см. главу N»,
   правит.
6. `PROGRESS.md` — итоговая статистика: слова по главам, страницы PDF
   (строка `Output written on … (N pages)` в `build/book.log`). Коммит
   по путям.
7. Отчёт заказчику: что готово, что `blocked` и почему, как пушить и
   включить GitHub Pages (см. `README.md`).

## Команды

- `scripts/check.sh NN` — цитаты ядра, `make all`/`make test` примеров
  главы, объём (`--require`), сайт, PDF, орфография
  (`build/spelling-NN.txt`, только предупреждение). Без NN — все главы,
  активные в `SUMMARY.md`, и их примеры. Итог — последняя строка
  `check: OK` / `check: FAILED`.
- `python3 scripts/chapter_stats.py [--require] FILE` →
  `words=N labs=M overview=yes|no`; `--require`: глава 00 — от 4000 слов,
  остальные — от 10000 слов, от 3 лабораторных, есть «Общая картина».
- `python3 scripts/verify_kernel_quotes.py FILE...` — сверка цитат ядра.
- `scripts/build-site.sh` → `book/`; `scripts/build-pdf.sh` →
  `build/linux-inside.pdf`.

## Карта глав

Порядок работы: **03 (пилот), затем 00, 01, 02, 04, 05, …, 25.**
`FILE = src/<часть>/NN-<slug>.md`, `EXAMPLES_DIR = examples/NN-<slug>`.

| NN | Часть (каталог) | slug | Заголовок |
|----|-----------------|------|-----------|
| 00 | part-1-foundation | preface | Предисловие |
| 01 | part-1-foundation | architecture | Архитектура Linux |
| 02 | part-1-foundation | boot | Загрузка системы |
| 03 | part-1-foundation | syscalls | Системные вызовы |
| 04 | part-1-foundation | linking | Компоновка и библиотеки |
| 05 | part-2-processes | processes | Процессы |
| 06 | part-2-processes | threads | Потоки |
| 07 | part-2-processes | scheduler | Планировщик |
| 08 | part-2-processes | signals | Сигналы |
| 09 | part-3-memory | virtual-memory | Виртуальная память |
| 10 | part-3-memory | allocators | Аллокаторы памяти |
| 11 | part-3-memory | page-cache-reclaim | Page cache, swap и reclaim |
| 12 | part-4-sync-ipc | kernel-sync | Синхронизация в ядре |
| 13 | part-4-sync-ipc | ipc | Межпроцессное взаимодействие |
| 14 | part-5-io | vfs | VFS |
| 15 | part-5-io | filesystems | Файловые системы |
| 16 | part-5-io | io-models | Модели ввода-вывода |
| 17 | part-5-io | block-layer | Блочный уровень |
| 18 | part-6-hardware | interrupts | Прерывания и отложенная работа |
| 19 | part-6-hardware | time | Время и таймеры |
| 20 | part-6-hardware | modules-drivers | Модули и драйверы |
| 21 | part-6-hardware | networking | Сетевой стек |
| 22 | part-7-isolation | security | Права, capabilities, LSM, seccomp |
| 23 | part-7-isolation | namespaces-cgroups | Namespaces и cgroups v2 |
| 24 | part-7-isolation | tracing | Трассировка и наблюдаемость |
| 25 | part-8-software | packages | Пакеты и пакетные менеджеры |

Структура `SUMMARY.md`: «Предисловие» (00) — prefix chapter без номера,
строка `[Предисловие](…)` без маркера списка перед первой частью (файл
лежит в каталоге `part-1-foundation`). Дальше части: «Часть I. Фундамент»
(01–04), «Часть II. Процессы» (05–08), «Часть III. Память» (09–11),
«Часть IV. Синхронизация и IPC» (12–13), «Часть V. Файлы и ввод-вывод»
(14–17), «Часть VI. Ядро и железо» (18–21), «Часть VII. Изоляция
и наблюдаемость» (22–24), «Часть VIII. Программы в системе» (25).
mdBook нумерует главы сквозь части: 01 → 1, …, 25 → 25; в PDF то же
(Предисловие — `\chapter*`, в оглавлении есть).

### Темы глав (`{{TOPICS}}`)

Это минимум; автор расширяет его тем, что важно для понимания и для 7.0.
Термины — по правилу `STYLE.md`, раздел 2.

- **00 Предисловие.** Без «Общей картины», лабораторных и вопросов,
  минимум 4000 слов. Как читать книгу (от общего к частному, «Общая
  картина» в начале каждой главы, лабораторные, задания со звёздочкой);
  как подготовить окружение (список пакетов apt из `README.md`,
  `scripts/setup.sh` и что он кладёт в `.cache/`); устройство дерева
  исходников ядра (`arch/`, `kernel/`, `mm/`, `fs/`, `include/` …) и
  навигация по нему (`ctags`, `cscope`, `grep -rn`, документация
  в `Documentation/`); версия ядра 7.0 и почему цитаты именно из неё;
  соглашения книги (термины, маркер `// linux:`, приглашения `$`/`#`,
  каталоги `examples/`, `make all`/`make test`).
- **01 Архитектура Linux.** Ядро и user space; режимы процессора и кольца
  защиты (ring 0/3) на x86-64; монолитное ядро и загружаемые модули,
  сравнение с микроядром; основные подсистемы ядра (процессы и
  планировщик, память, VFS и файловые системы, блочный уровень, сеть,
  драйверы) и связи между ними; три способа войти в ядро — системный
  вызов, прерывание, исключение; процесс в ядре и в user space;
  интерфейсы ядра наружу (системные вызовы, `/proc`, `/sys`, `ioctl`,
  netlink); карта книги по этим подсистемам.
- **02 Загрузка системы.** Прошивка UEFI (и отличие от BIOS), ESP, загрузчик
  (GRUB, systemd-boot), образ ядра bzImage и командная строка ядра;
  распаковка и ранний код ядра, `start_kernel()` и основные этапы
  инициализации; initramfs, его содержимое и задача; монтирование корня
  и `switch_root`; первый процесс (PID 1), `kernel_init`, systemd: units,
  targets, зависимости; `dmesg`, `systemd-analyze` для разбора загрузки.
- **03 Системные вызовы.** Путь от glibc до `entry_SYSCALL_64`, ABI
  регистров x86-64, инструкция `syscall`, MSR_LSTAR, `do_syscall_64`,
  `sys_call_table` и `SYSCALL_DEFINE`, возврат и errno, `syscall(2)` вручную
  и через inline asm, vDSO (`clock_gettime`), `strace` и `ptrace`,
  стоимость системного вызова, seccomp как фильтр на этом пути (кратко,
  со ссылкой на главу 22).
- **04 Компоновка и библиотеки.** ELF: заголовок, секции и сегменты,
  таблицы символов; компиляция и компоновка (`ld`), релокации; статические
  библиотеки (`ar`, порядок поиска символов); динамические библиотеки,
  PIC, PLT/GOT, lazy binding; динамический загрузчик `ld.so` (поиск
  библиотек, `RPATH`/`RUNPATH`, `ld.so.cache`), `dlopen`; `LD_PRELOAD`
  и перехват функций; версии символов и soname; инструменты `readelf`,
  `objdump`, `nm`, `ldd`.
- **05 Процессы.** `task_struct`, состояния процесса; fork/clone/exec,
  copy-on-write; загрузка ELF ядром (`binfmt_elf`), стек и auxv; дерево
  процессов; завершение, зомби, `wait`, reparenting к init/subreaper;
  `/proc/<pid>`.
- **06 Потоки.** Потоки как задачи с общим `mm`; флаги `clone`; NPTL
  и `pthread_create` изнутри; thread group и TID; TLS (регистр FS);
  futex и как на нём построены мьютексы и условные переменные.
- **07 Планировщик.** EEVDF (и история O(1), CFS), scheduling classes
  (stop, deadline, RT, fair, idle), runqueue, vruntime/lag/deadline, nice
  и веса, RT-политики `SCHED_FIFO`/`SCHED_RR`, `SCHED_DEADLINE`; context
  switch (`schedule()`, `__switch_to`), preemption; балансировка между
  CPU, affinity.
- **08 Сигналы.** Генерация и доставка, pending и маски, действия по
  умолчанию, обработчики и `sigaction`, sigframe на стеке и `rt_sigreturn`,
  прерывание системных вызовов (`EINTR`, `SA_RESTART`), real-time сигналы,
  сигналы и потоки, `signalfd`.
- **09 Виртуальная память.** Виртуальные адреса, page tables
  (4- и 5-уровневые), MMU, TLB и его сброс; `mm_struct`, VMA и
  `/proc/<pid>/maps`; page fault: обработка, demand paging, COW;
  `mmap` и его виды; адресное пространство ядра.
- **10 Аллокаторы памяти.** Физическая память: zones, buddy allocator;
  slab и SLUB, kmalloc и vmalloc; аллокация в user space: `brk`/`mmap`,
  malloc в glibc (arenas, bins, tcache); overcommit.
- **11 Page cache, swap и reclaim.** Page cache и путь чтения/записи
  файла, dirty pages и writeback; anonymous memory и swap; reclaim, LRU
  и MGLRU, kswapd; OOM killer; huge pages и THP.
- **12 Синхронизация в ядре.** Гонки и контексты выполнения; атомарные
  операции; spinlock, mutex, rwlock, semaphore; RCU; memory barriers
  и модель памяти ядра; lockdep.
- **13 Межпроцессное взаимодействие.** pipe и FIFO, UNIX domain sockets
  (в том числе передача file descriptor), shared memory (System V и
  POSIX), семафоры, message queues, eventfd; что каждое из них делает
  в ядре.
- **14 VFS.** Объекты VFS: superblock, inode, dentry, file; таблица file
  descriptor процесса; путь `open()` → path lookup → `struct file`;
  `read`/`write` через `file_operations`; монтирование и mount points.
- **15 Файловые системы.** ext4 на диске (superblock, группы блоков,
  inode, extents, каталоги), журнал (jbd2) и режимы журналирования;
  procfs и sysfs; tmpfs; FUSE.
- **16 Модели ввода-вывода.** Блокирующий и неблокирующий ввод-вывод;
  select/poll/epoll и их устройство в ядре (edge/level-triggered);
  io_uring: кольца, SQE/CQE, режимы.
- **17 Блочный уровень.** `bio` и `request`, blk-mq и аппаратные очереди,
  I/O schedulers (mq-deadline, BFQ, kyber, none), plugging, путь запроса
  до драйвера; `iostat`, `/sys/block`.
- **18 Прерывания и отложенная работа.** Аппаратные прерывания, IDT, APIC,
  `/proc/interrupts`; top half и bottom half; softirq, tasklet, workqueue,
  threaded IRQ; ksoftirqd.
- **19 Время и таймеры.** clocksource и clockevents, jiffies и HZ,
  tickless (NO_HZ), hrtimer, таймерное колесо; `clock_gettime` и vDSO,
  POSIX-таймеры, timerfd.
- **20 Модули и драйверы.** Модуль hello, символьное устройство с
  `read`/`write`/`ioctl`, `/proc`- и `/sys`-интерфейсы, модель устройств
  (bus, device, driver, kobject), udev. Все модули собираются через kbuild
  в `make all` (не загружаются).
- **21 Сетевой стек.** Сокеты в ядре, `sk_buff`, путь пакета на приём
  (NAPI, softirq) и на передачу (qdisc), TCP изнутри (установление
  соединения, окна, congestion control), netfilter и nftables.
- **22 Права, capabilities, LSM, seccomp.** DAC: владелец, группа, биты
  прав, `struct cred`; uid/euid/suid/fsuid и setuid-программы;
  capabilities и их наборы (permitted, effective, inheritable, bounding,
  ambient), file capabilities; LSM hooks; SELinux, AppArmor, Landlock;
  seccomp-bpf; `no_new_privs`.
- **23 Namespaces и cgroups v2.** Виды namespace (mnt, pid, net, uts,
  ipc, user, cgroup, time), `clone`/`unshare`/`setns`; cgroups v2:
  иерархия, controllers (cpu, memory, io, pids); контейнер своими руками
  из namespace, cgroup, pivot_root и seccomp.
- **24 Трассировка и наблюдаемость.** tracefs и ftrace (function,
  function_graph, tracepoints), trace-cmd; perf (счётчики, sampling,
  `perf record`/`report`); kprobes и uprobes; eBPF (verifier, maps,
  program types) и bpftrace.
- **25 Пакеты и пакетные менеджеры.** Форматы deb/rpm/apk, сборка пакетов,
  устройство dpkg/apt/rpm/apk внутри (базы, maintainer scripts,
  разрешение зависимостей, подписи). Реально собрать `.deb`
  (`dpkg-deb --build` и `dpkg-buildpackage`) и `.rpm` (`rpmbuild`);
  разобрать `.apk` через `.cache/tools/apk.static`. Разобрать
  `ar`/`cpio`/`tar` внутри пакетов, `/var/lib/dpkg`, rpmdb, решатель
  зависимостей apt.
