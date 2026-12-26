# Namespaces и cgroups v2

## Общая картина

Процесс (process) в Linux по умолчанию видит всю машину: все остальные
процессы в `ps`, все точки монтирования, все сетевые интерфейсы, одно
имя хоста, одни часы. И по умолчанию он может потребить сколько угодно
процессорного времени, памяти и операций ввода-вывода: ограничения
`setrlimit()` действуют на один процесс и легко обходятся порождением
новых. Контейнер — Docker, Podman, под Kubernetes, служба systemd
с `PrivateNetwork=` — это процесс, у которого обе эти вещи изменены:
он видит **свою** часть системы и потребляет **ограниченную** долю
ресурсов. Ядро (kernel) не знает слова «контейнер». Оно предоставляет
два независимых механизма, из которых контейнер собирается в user
space, и эта глава — о них.

**Namespace** — механизм, который даёт группе процессов собственный
экземпляр какого-то глобального ресурса системы. Ресурс при этом не
копируется целиком: ядро заводит новый объект-«пространство», и все
обращения процесса к ресурсу идут через этот объект. Видов namespace
восемь:

| Вид | Что изолирует |
|-----|---------------|
| mount | дерево точек монтирования |
| PID | нумерацию процессов |
| network | сетевые интерфейсы, адреса, маршруты, сокеты, netfilter |
| UTS | имя хоста и имя домена NIS |
| IPC | объекты System V IPC и очереди сообщений POSIX |
| user | uid, gid и capability |
| cgroup | видимый корень иерархии cgroup |
| time | смещения часов `CLOCK_MONOTONIC` и `CLOCK_BOOTTIME` |

Каждая задача (task) ссылается на свои namespace: семь из них собраны
в структуре `struct nsproxy`, на которую указывает поле
`task_struct->nsproxy`, а user namespace хранится в учётных данных
задачи, `cred->user_ns` (структуру `cred` мы разобрали в главе 22).
Задачи, у которых все namespace общие, делят один `nsproxy`. Новые
namespace создаются тремя системными вызовами (system call):
`clone()` (и `clone3()`) с флагами `CLONE_NEW*` создаёт потомка сразу
в новых namespace, `unshare()` переводит в новые namespace сам
вызывающий процесс, а `setns()` переводит процесс в **уже
существующий** namespace другого процесса. Каждый namespace виден
в user space как файл `/proc/<pid>/ns/<вид>` на специальной файловой
системе nsfs: по номеру inode этого файла namespace можно сравнивать,
открытый file descriptor держит namespace живым, и именно его
принимает `setns()`.

User namespace среди них особый. Он изолирует не ресурс, а **права**:
uid внутри него отображаются на другие uid снаружи, а capability,
полученные внутри, действуют только на ресурсы, принадлежащие этому
user namespace. Каждый другой namespace при создании запоминает
user namespace создателя как владельца. Поэтому создать новый user
namespace может непривилегированный процесс, а создав его, он
становится «root» внутри и уже может создавать остальные виды
namespace — так работают rootless-контейнеры. Как capability
привязаны к user namespace, мы разобрали в главе 22; здесь мы
посмотрим на сами отображения uid и на иерархию владения.

**Cgroup** (control group) — второй механизм: иерархическая группа
процессов, к которой ядро применяет учёт и ограничения ресурсов.
Иерархия cgroup — дерево каталогов на файловой системе `cgroup2`
(обычно `/sys/fs/cgroup`); каждый процесс находится ровно в одном
узле дерева, а файлы в каталоге узла — интерфейс к **контроллерам**
(controllers): `memory.max` ограничивает память группы, `cpu.max` —
процессорное время, `pids.max` — число задач, `io.max` — пропускную
способность дисков. Контроллер — это подсистема ядра, которая
встраивается в нужное место: memory — в путь выделения страниц
(page) для процесса и в page cache, cpu — в планировщик (scheduler),
io — в блочный уровень, pids — в `fork()`. Ограничения иерархичны:
лимит родителя действует на сумму всех потомков, поэтому
администратор может отдать поддерево в управление другому
пользователю или контейнеру, и тот не превысит выделенного.

Вторая версия cgroup (v2, «unified hierarchy») появилась в Linux 4.5
и заменила первую, в которой у каждого контроллера была своя
независимая иерархия. В v2 иерархия одна, процесс находится в одном
узле, контроллеры включаются для поддеревьев, а процессы живут только
в листьях. Современные дистрибутивы и systemd работают только с v2,
и в этой главе мы говорим о ней.

Как всё это складывается вместе, видно на схеме контейнера, который
мы соберём в конце главы:

```text
 host: init_user_ns, init_pid_ns, ...           /sys/fs/cgroup  (cgroup2)
   │                                              ├── system.slice/
   │ clone3(CLONE_NEWNS|NEWPID|NEWUTS|            ├── user.slice/
   │        NEWIPC|NEWNET|NEWCGROUP|              └── minict.4242/   ← cgroup
   │        CLONE_INTO_CGROUP)                          memory.max  64M
   ↓                                                    pids.max    32
 ┌─ процесс-контейнер (PID 4242 снаружи, PID 1 внутри) ─────────────────┐
 │ task_struct                                                          │
 │   ├─ nsproxy ─→ mnt_ns   : своё дерево, корень после pivot_root      │
 │   │             uts_ns   : hostname "minict"                         │
 │   │             ipc_ns   : пустые таблицы System V                   │
 │   │             pid_ns   : нумерация с 1                             │
 │   │             net_ns   : только lo                                 │
 │   │             cgroup_ns: корень = minict.4242                      │
 │   │             time_ns  : общий с хостом                            │
 │   ├─ cred ────→ user_ns  : общий с хостом (root = root)              │
 │   │             cap_bset : 14 capability вместо 41                   │
 │   ├─ seccomp ─→ фильтр: unshare, setns, clone(NEW*), bpf → EPERM     │
 │   └─ cgroups ─→ css_set ─→ memory, pids, cpu, io css узла minict     │
 └──────────────────────────────────────────────────────────────────────┘
```

Схема показывает разделение обязанностей. Namespace отвечают на
вопрос «что процесс **видит**»: какое дерево файлов, какие процессы,
какую сеть. Cgroup отвечает на вопрос «сколько процесс **потребляет**».
Механизмы главы 22 — учётные данные, capability, LSM, seccomp —
отвечают на вопрос «что процессу **разрешено**». Ни один из трёх не
заменяет другие: процесс в своём mount namespace, но с `CAP_SYS_ADMIN`
в начальном user namespace, может смонтировать диск хоста и выйти из
изоляции; процесс в cgroup с лимитом памяти, но в общем PID namespace,
видит и может трассировать чужие процессы. Контейнер безопасен
настолько, насколько аккуратно собраны все три слоя.

Ещё одно важное свойство: изоляция namespace — это не виртуализация.
Все контейнеры работают на одном ядре, в одном адресном пространстве
ядра, с одним планировщиком и одним page cache. Системный вызов
из контейнера выполняется тем же кодом, что и вызов с хоста; разница
только в том, через какой `nsproxy` и какой `cred` этот код смотрит на
мир. Отсюда и дешевизна контейнеров (нет второго ядра, нет эмуляции
устройств), и их слабость (уязвимость в ядре — общая для всех).

Порядок главы такой. Сначала мы обсудим, зачем понадобились namespace
и cgroups и как они появились. Затем разберём общий каркас namespace
в ядре: `nsproxy`, `ns_common`, файлы nsfs и время жизни. Потом —
системные вызовы `clone()`, `unshare()` и `setns()` и проверки прав
в них. Дальше по очереди виды namespace: user (отображения uid),
PID (номера на нескольких уровнях и особая роль init), mount (копия
дерева, propagation, `pivot_root`), затем UTS, IPC, network, cgroup
и time. Вторая половина главы — cgroups v2: файловая система
`cgroup2`, структуры `cgroup`, `cgroup_subsys_state` и `css_set`,
правила иерархии и делегирования, затем контроллеры pids, memory, cpu,
io и остальные. В конце мы соберём контейнер своими руками — из
`clone3()`, cgroup, `pivot_root()`, урезанных capability
и seccomp-фильтра — и сравним его с тем, что делают настоящие
runtime. Все примеры этой книги выполняются внутри Docker-контейнера,
и мы будем пользоваться этим: многое из главы видно изнутри, без прав
root, в `/proc/self/ns` и `/sys/fs/cgroup`.

## Зачем нужна изоляция

### Одно ядро — много «машин»

Задача, которую решают namespace и cgroups, старше Linux: запустить на
одной машине несколько независимых наборов программ так, чтобы они не
мешали друг другу. «Не мешать» означает три разные вещи. Программы не
должны **видеть** друг друга: веб-сервер одного клиента хостинга не
должен находить в `ps` процессы другого и читать его файлы. Программы
не должны **конфликтовать** за имена: два экземпляра PostgreSQL
хотят слушать один и тот же порт 5432, две сборки хотят писать
в один и тот же `/usr/lib`, два сервиса хотят каждый своё имя хоста.
И программы не должны **отнимать** друг у друга ресурсы: утечка памяти
в одном сервисе не должна приводить к тому, что OOM killer убьёт
соседний.

Классическое решение — виртуальная машина: гипервизор эмулирует
оборудование, в каждой машине работает своё ядро, и изоляция полная.
Цена тоже полная: каждое ядро занимает память, у каждого свой page
cache, свои таблицы, свой планировщик, а переход между гостевым ядром
и гипервизором стоит дорого. Для тысяч мелких сервисов на одной машине
это неэффективно. Альтернатива — изоляция **внутри одного ядра**: ядро
у всех общее, но каждое его представление о мире (список процессов,
дерево файлов, сеть) может существовать в нескольких экземплярах,
а учёт ресурсов ведётся по группам процессов. Это и есть namespace
и cgroups.

### От `chroot` к namespaces

Первым механизмом изоляции в UNIX был `chroot(2)` (Version 7 Unix,
1979). Он меняет корневой каталог (directory) процесса: путь `/`
в этом процессе начинает разрешаться в выбранный каталог, и файлы вне
его поддерева становятся недоступны по именам. В Linux корень и
текущий каталог хранятся в `task_struct->fs` (структура `fs_struct`,
см. главу 14), и `chroot()` просто меняет в ней поле `root`. Но
`chroot` изолирует только имена файлов. Процесс в `chroot` видит
все процессы системы, может послать им сигнал (signal), видит все
сетевые интерфейсы, а с правами root легко выходит наружу: достаточно
сделать ещё один `chroot` во вложенный каталог, оставаясь текущим
каталогом снаружи, и подняться через `..`. Да и точки монтирования
у всех общие.

FreeBSD в 2000 году добавила jail — `chroot`, к которому привязаны
собственный IP-адрес, имя хоста и ограничения для root. В Linux
похожие решения (Linux-VServer, OpenVZ) жили как большие внешние
патчи. В основное ядро пошёл другой путь: вместо одного монолитного
объекта «контейнер» изолировать каждый глобальный ресурс отдельно
и дать user space комбинировать их как угодно. Первым в Linux 2.4.19
(2002) появился mount namespace — флаг `CLONE_NEWNS` («new
namespace»: тогда никто не предполагал, что видов будет больше, и
название осталось без уточнения). За ним последовали UTS и IPC
(2.6.19, 2006), PID (2.6.24, 2008), network (с 2.6.24 по 2.6.29),
user namespace (завершён в 3.8, 2013), cgroup namespace (4.6, 2016)
и time namespace (5.6, 2020).

Раздельность — главное свойство этого дизайна. Systemd помещает
службу в отдельный mount namespace, чтобы сделать `/home` недоступным
(`ProtectHome=`), и в отдельный network namespace, чтобы отключить ей
сеть (`PrivateNetwork=`), не трогая остальное. Браузер Chromium
запирает процессы отрисовки в новые user, PID и network namespace.
`ip netns` создаёт сетевые namespace без всего остального, а
`unshare --map-root-user` — только user namespace. Контейнерный
runtime включает сразу все.

### От `rlimit` к cgroups

Ограничение ресурсов в UNIX тоже исторически было устроено вокруг
одного процесса. `setrlimit(2)` задаёт пределы: `RLIMIT_AS` —
размер адресного пространства, `RLIMIT_CPU` — процессорное время,
`RLIMIT_NPROC` — число процессов пользователя, `RLIMIT_NOFILE` —
число открытых файлов. У этих пределов два недостатка. Первый: почти
все они действуют на каждый процесс по отдельности. Ограничив
`RLIMIT_AS` в 1 ГиБ, мы не помешаем сервису запустить десять
процессов по гигабайту. Второй: они считают не то. `RLIMIT_AS`
ограничивает виртуальное адресное пространство, а не физическую
память; page cache, который процесс наполняет чтением файлов, и
память ядра, выделенная от его имени (сокетные буферы, inode, dentry),
в него не входят вовсе.

Нужна была группа процессов, которая наследуется при `fork()` и
от которой нельзя уйти, и учёт ресурсов по этой группе в тех местах
ядра, где ресурс реально расходуется. Инженеры Google предложили
такой механизм в 2006 году под названием «process containers»; в Linux
2.6.24 (2008) он вошёл как **cgroups**. Первая версия разрешала
монтировать несколько независимых иерархий и привязывать к каждой
любой набор контроллеров. Эта гибкость оказалась ошибкой, и в Linux
4.5 (2016) стабильной стала вторая версия с единой иерархией. Почему
так вышло, мы разберём в разделе о cgroups v2.

### Контейнер — не объект ядра

Сочетание namespace и cgroups дало то, что в 2008 году стало проектом
LXC, а в 2013 — Docker (поначалу работавшим поверх LXC). Сегодня
контейнер описывается стандартом OCI (Open Container Initiative):
образ — набор слоёв файловой системы, а конфигурация — JSON-файл,
в котором перечислены namespace, лимиты cgroup, точки монтирования,
capability и seccomp-профиль. Программа `runc` (или `crun`) читает этот
файл и выполняет ровно ту последовательность системных вызовов,
которую мы повторим в конце главы.

Важно понимать следствие: в ядре нет структуры «контейнер», нет
идентификатора контейнера, нет системного вызова «создать контейнер».
Есть процесс, у которого `nsproxy` указывает на непервичные namespace,
`cred` — на урезанные capability, `seccomp` — на фильтр, а `cgroups` —
на узел иерархии с лимитами. Каждый из этих признаков независим, и
каждый можно наблюдать и менять отдельно. Можно войти в network
namespace контейнера, не входя в его mount namespace, и запустить там
`tcpdump` с хоста — так работает `nsenter --net`. Можно поместить
процесс хоста в cgroup контейнера. «Контейнер» существует только как
соглашение между runtime и тем, кто им пользуется.

## Namespaces: общий каркас

### Восемь видов

Прежде чем разбирать устройство, сведём виды namespace в одну таблицу:
флаг, которым namespace создаётся, структуру ядра, которая его
описывает, и версию ядра, в которой он появился.

| Вид | Флаг | Структура | С версии |
|-----|------|-----------|----------|
| mount | `CLONE_NEWNS` | `struct mnt_namespace` | 2.4.19 |
| UTS | `CLONE_NEWUTS` | `struct uts_namespace` | 2.6.19 |
| IPC | `CLONE_NEWIPC` | `struct ipc_namespace` | 2.6.19 |
| PID | `CLONE_NEWPID` | `struct pid_namespace` | 2.6.24 |
| network | `CLONE_NEWNET` | `struct net` | 2.6.24 |
| user | `CLONE_NEWUSER` | `struct user_namespace` | 3.8 |
| cgroup | `CLONE_NEWCGROUP` | `struct cgroup_namespace` | 4.6 |
| time | `CLONE_NEWTIME` | `struct time_namespace` | 5.6 |

Флаги лежат в `include/uapi/linux/sched.h` рядом с остальными флагами
`clone()` и занимают свободные биты, которые оставались на момент
добавления: `CLONE_NEWNS` равен `0x20000`, а `CLONE_NEWTIME` — `0x80`.
Последний бит лежит в младшем байте `CSIGNAL`, где `clone()` передаёт
сигнал завершения потомка, поэтому time namespace можно создать только
через `unshare()` или `clone3()`, у которого сигнал вынесен в отдельное
поле. Все виды устроены по одному образцу:
у каждого есть объект-экземпляр, начальный экземпляр, созданный при
загрузке (`init_uts_ns`, `init_net`, `init_pid_ns` и так далее),
функция копирования `copy_*()`, которая при создании процесса или
`unshare()` либо берёт ссылку на старый экземпляр, либо создаёт новый,
и набор операций для `/proc/<pid>/ns`. Разберём этот общий каркас.

### `nsproxy`: набор namespace задачи

Задача ссылается на свои namespace не напрямую, а через промежуточную
структуру:

```c
// linux: include/linux/nsproxy.h
/*
 * A structure to contain pointers to all per-process
 * namespaces - fs (mount), uts, network, sysvipc, etc.
 *
 * The pid namespace is an exception -- it's accessed using
 * task_active_pid_ns.  The pid namespace here is the
 * namespace that children will use.
 *
 * 'count' is the number of tasks holding a reference.
 * The count for each namespace, then, will be the number
 * of nsproxies pointing to it, not the number of tasks.
 *
 * The nsproxy is shared by tasks which share all namespaces.
 * As soon as a single namespace is cloned or unshared, the
 * nsproxy is copied.
 */
struct nsproxy {
	refcount_t count;
	struct uts_namespace *uts_ns;
	struct ipc_namespace *ipc_ns;
	struct mnt_namespace *mnt_ns;
	struct pid_namespace *pid_ns_for_children;
	struct net 	     *net_ns;
	struct time_namespace *time_ns;
	struct time_namespace *time_ns_for_children;
	struct cgroup_namespace *cgroup_ns;
};
```

Комментарий объясняет почти всё устройство.

- `nsproxy` — разделяемый объект. Тысячи процессов обычной системы
  живут в одних и тех же namespace и указывают на один и тот же
  `init_nsproxy`; `fork()` без флагов `CLONE_NEW*` лишь увеличивает
  `count`. Новый `nsproxy` создаётся, только когда хотя бы один
  namespace меняется, — и тогда в нём меняется один указатель,
  а остальные копируются со ссылками на прежние объекты.
- Счётчик ссылок каждого namespace считает не задачи, а `nsproxy`.
  Это экономия: при `fork()` не нужно трогать восемь счётчиков, хватает
  одного.
- **PID namespace — исключение.** В `nsproxy` лежит
  `pid_ns_for_children` — namespace, в котором будут созданы **потомки**
  задачи. Собственный PID namespace задачи определяется не через
  `nsproxy`, а через её `struct pid` (функция `task_active_pid_ns()`):
  номер процесса выдаётся один раз при создании и не может поменяться,
  поэтому и namespace, к которому относится номер, у задачи постоянен.
  Мы вернёмся к этому в разделе о PID namespace.
- Time namespace устроен так же, как PID: у задачи есть текущий
  `time_ns` и `time_ns_for_children`. Причина похожая — смещения часов
  попадают в страницу vDSO при отображении в адресное пространство, и
  менять их на лету у работающего процесса ядро не берётся.
- User namespace в `nsproxy` нет вовсе: он хранится в `cred->user_ns`,
  потому что определяет права, а права — это учётные данные.

### `ns_common`: общая часть каждого namespace

Каждая структура namespace встраивает в себя `struct ns_common` — поле
`ns`. Через него с любым namespace работает общий код: nsfs, `setns()`,
`listns()`. В 7.0 эта структура заметно выросла; вот её начало:

```c
// linux: include/linux/ns/ns_common_types.h
struct ns_common {
	struct {
		refcount_t __ns_ref; /* do not use directly */
	} ____cacheline_aligned_in_smp;
	u32 ns_type;
	struct dentry *stashed;
	const struct proc_ns_operations *ops;
	unsigned int inum;
	union {
		struct ns_tree;
		struct rcu_head ns_rcu;
	};
};
```

- `__ns_ref` — основной счётчик ссылок, от которого зависит, когда
  объект освобождается. Он вынесен в отдельную кэш-линию: его меняют
  с разных процессоров (CPU) при каждом создании и завершении задач,
  и соседние поля не должны страдать от ложного разделения.
- `ns_type` — вид namespace, равный соответствующему флагу
  `CLONE_NEW*`. Значение `NS_GET_NSTYPE` из nsfs возвращает именно его.
- `stashed` — закэшированный dentry файла nsfs, чтобы повторное
  открытие `/proc/<pid>/ns/net` не создавало новый inode.
- `ops` — таблица операций вида (её разберём ниже).
- `inum` — номер inode, который видно в `ls -l /proc/self/ns`. У
  начальных namespace он фиксирован, у остальных выдаётся из общего
  с procfs пула номеров начиная с `0xF0000000` (4026531840) и
  переиспользуется после уничтожения namespace.
- `ns_tree` — узлы деревьев, в которые ядро 7.0 вставляет каждый
  namespace: общее дерево всех namespace, дерево по виду и дерево по
  владельцу. В этой же структуре лежат 64-битный идентификатор `ns_id`
  и второй счётчик, `__ns_ref_active`, о котором пойдёт речь в разделе
  о времени жизни.

Таблица операций — то, что отличает один вид от другого для общего
кода:

```c
// linux: include/linux/proc_ns.h
struct proc_ns_operations {
	const char *name;
	const char *real_ns_name;
	struct ns_common *(*get)(struct task_struct *task);
	void (*put)(struct ns_common *ns);
	int (*install)(struct nsset *nsset, struct ns_common *ns);
	struct user_namespace *(*owner)(struct ns_common *ns);
	struct ns_common *(*get_parent)(struct ns_common *ns);
} __randomize_layout;
```

`name` — имя файла в `/proc/<pid>/ns` (`real_ns_name` нужен для
`pid_for_children` и `time_for_children`, которые показывают namespace
вида `pid` и `time`). `get` берёт ссылку на namespace данной задачи,
`put` — отпускает. `install` вызывается из `setns()`: проверяет права
и подменяет указатель в будущем `nsproxy`. `owner` возвращает user
namespace-владельца, `get_parent` — родителя для иерархических видов
(user и PID). Для UTS таблица короткая:

```c
// linux: kernel/utsname.c
const struct proc_ns_operations utsns_operations = {
	.name		= "uts",
	.get		= utsns_get,
	.put		= utsns_put,
	.install	= utsns_install,
	.owner		= utsns_owner,
};
```

`get_parent` нет: UTS namespace не образуют иерархии, все они плоские
копии, а связаны между собой только через владельцев — user namespace.

### Файлы `/proc/<pid>/ns` и nsfs

В user space namespace представлены файлами. Посмотрим на свои:

```text
$ ls -l /proc/self/ns
total 0
lrwxrwxrwx 1 claudeuser claudegroup 0 Dec 26 03:18 cgroup -> cgroup:[4026533115]
lrwxrwxrwx 1 claudeuser claudegroup 0 Dec 26 03:18 ipc -> ipc:[4026533113]
lrwxrwxrwx 1 claudeuser claudegroup 0 Dec 26 03:18 mnt -> mnt:[4026533110]
lrwxrwxrwx 1 claudeuser claudegroup 0 Dec 26 03:18 net -> net:[4026533116]
lrwxrwxrwx 1 claudeuser claudegroup 0 Dec 26 03:18 pid -> pid:[4026533114]
lrwxrwxrwx 1 claudeuser claudegroup 0 Dec 26 03:18 pid_for_children -> pid:[4026533114]
lrwxrwxrwx 1 claudeuser claudegroup 0 Dec 26 03:18 time -> time:[4026533168]
lrwxrwxrwx 1 claudeuser claudegroup 0 Dec 26 03:18 time_for_children -> time:[4026533168]
lrwxrwxrwx 1 claudeuser claudegroup 0 Dec 26 03:18 user -> user:[4026531837]
lrwxrwxrwx 1 claudeuser claudegroup 0 Dec 26 03:18 uts -> uts:[4026533112]
```

Каждая запись выглядит как символическая ссылка, но это «магическая»
ссылка procfs того же рода, что `/proc/<pid>/exe`: её цель —
не путь, а объект ядра. Строка `net:[4026533116]` — только текстовое
представление для `readlink()`; при открытии ядро не разбирает её,
а сразу выдаёт файл на псевдофайловой системе nsfs, inode которого
соответствует namespace. Номер в скобках — тот самый `ns->inum`,
и он же — номер inode этого файла:

```text
$ stat -L -c '%i' /proc/self/ns/uts
4026533112
$ stat -f -c '%T' /proc/self/ns/uts
nsfs
```

Два процесса находятся в одном namespace тогда и только тогда, когда
у их файлов совпадают номер inode и номер устройства. Так работает
утилита `lsns`: она обходит `/proc/*/ns` и группирует процессы по
номерам.

```text
$ lsns
        NS TYPE   NPROCS PID USER       COMMAND
4026531837 user       11   1 claudeuser bash
4026533110 mnt        11   1 claudeuser bash
4026533112 uts        11   1 claudeuser bash
4026533113 ipc        11   1 claudeuser bash
4026533114 pid        11   1 claudeuser bash
4026533115 cgroup     11   1 claudeuser bash
4026533116 net        11   1 claudeuser bash
4026533168 time       11   1 claudeuser bash
```

Это уже живая информация о нашем окружении. User namespace имеет номер
4026531837, то есть `0xEFFFFFFD`: это фиксированный номер начального
user namespace, `USER_NS_INIT_INO` из `include/uapi/linux/nsfs.h`.
Значит, Docker не создавал для нас user namespace: uid 1000 внутри
контейнера — это uid 1000 хоста. Все остальные семь номеров больше
`0xF0000000`, то есть выданы динамически: mount, UTS, IPC, PID,
cgroup, network и time namespace у контейнера свои. Процесс 1 внутри
— `bash`, а не `systemd` хоста: у нас свой PID namespace.

Открытый файл nsfs поддерживает несколько `ioctl()` (заголовок
`include/uapi/linux/nsfs.h`): `NS_GET_NSTYPE` возвращает вид,
`NS_GET_USERNS` — новый file descriptor на user namespace-владельца,
`NS_GET_PARENT` — на родителя (для user и PID), `NS_GET_OWNER_UID` —
uid создателя user namespace, `NS_GET_ID` — 64-битный идентификатор.
Программа `nsinfo` из примеров главы обходит `/proc/<pid>/ns`
и вызывает их для каждого файла:

```c
{{#include ../../examples/23-namespaces-cgroups/nsinfo.c:loop}}
```

```text
$ ./build/nsinfo
ns                inode      id    type            links
user              4026531837 3     CLONE_NEWUSER   owner EPERM uid 0 parent EPERM
mnt               4026533110 1155  CLONE_NEWNS     owner 4026531837
pid               4026533114 1158  CLONE_NEWPID    owner 4026531837 parent EPERM
pid_for_children  4026533114 1158  CLONE_NEWPID    owner 4026531837 parent EPERM
net               4026533116 1160  CLONE_NEWNET    owner 4026531837
uts               4026533112 1156  CLONE_NEWUTS    owner 4026531837
ipc               4026533113 1157  CLONE_NEWIPC    owner 4026531837
cgroup            4026533115 1159  CLONE_NEWCGROUP owner 4026531837
time              4026533168 1161  CLONE_NEWTIME   owner 4026531837
time_for_children 4026533168 1161  CLONE_NEWTIME   owner 4026531837
listns: ENOSYS
```

Разберём, что здесь видно.

- **Владельцы.** У всех семи namespace контейнера владелец — начальный
  user namespace (4026531837). Это и есть причина, по которой
  контейнер Docker без user namespace опасен при наличии capability:
  `CAP_SYS_ADMIN`, проверенная относительно владельца, — это
  `CAP_SYS_ADMIN` хоста.
- **Идентификаторы.** `id 3` у user namespace — фиксированный
  `USER_NS_INIT_ID`; у начальных namespace идентификаторы от 1 до 8.
  Остальные выдаются из глобального 64-битного счётчика и, в отличие
  от номеров inode, никогда не повторяются. Номер inode после
  уничтожения namespace может достаться новому, а `ns_id` — нет,
  поэтому для надёжной идентификации в 7.0 рекомендуется `NS_GET_ID`.
- **`EPERM` у владельца и родителя.** `NS_GET_USERNS` для начального
  user namespace и `NS_GET_PARENT` для нашего PID namespace отвечают
  отказом по одному правилу: процессу разрешено подниматься по
  иерархии только до своего собственного namespace, но не выше. Наш
  PID namespace вложен в начальный, но выйти к родителю — значит
  узнать о мире за пределами контейнера.
- **`listns: ENOSYS`.** Системный вызов `listns()` (номер 470, появился
  в 6.19) перечисляет идентификаторы namespace. Ядро 7.0 его знает,
  но seccomp-профиль Docker составлен по белому списку и неизвестные
  ему вызовы отклоняет с `ENOSYS`, чтобы программы решили, что
  вызова нет, и перешли на запасной путь. На хосте без такого
  фильтра непривилегированный процесс получит идентификаторы своих
  восьми namespace, а root в начальном PID namespace — всех.

### Время жизни namespace

Namespace живёт, пока на него есть ссылки. Ссылки держат: `nsproxy`
задач (и `cred` — для user namespace), открытые file descriptor на
файлы nsfs, bind mount такого файла и внутренние ссылки ядра (например,
каждый сокет держит свой network namespace, каждый `struct pid` — свой
PID namespace, каждый вложенный namespace — родительский и
user namespace-владельца). Когда последняя задача выходит, namespace
не обязательно исчезает.

На этом построена `ip netns add NAME`. Утилита создаёт network
namespace и делает bind mount файла `/proc/self/ns/net` на
`/run/netns/NAME`. Процесс `ip` завершается, но точка монтирования
держит namespace, и позже `ip netns exec NAME cmd` открывает этот файл
и вызывает `setns()`. Тот же приём использует runc, когда нужно
подготовить namespace заранее.

В ядре 7.0 у namespace два счётчика. Комментарий в
`include/linux/ns/ns_common_types.h` описывает их подробно; суть
такая. `__ns_ref` считает все ссылки и определяет, когда освобождается
память. `__ns_ref_active` считает только «активные» использования —
задачи, у которых namespace установлен в `nsproxy` или `cred`, открытые
file descriptor и bind mount. Пока активный счётчик больше нуля,
namespace виден в `listns()` и может быть открыт по file handle
(`open_by_handle_at()` на nsfs, тоже новинка последних версий). Когда
активных пользователей не осталось, namespace становится неактивным:
он ещё существует (например, его держит сокет или `f_cred` открытого
файла, переданного через UNIX-сокет), но из user space его больше не
найти. Начальные namespace активны всегда.

Число namespace ограничено. Для каждого вида есть sysctl
`user.max_<вид>_namespaces` в `/proc/sys/user/`, и ядро ведёт учёт
по паре «user namespace, uid создателя» (`struct ucounts`, функции
`inc_uts_namespaces()` и подобные). Лимит задаётся отдельно в каждом
user namespace и действует на всё его поддерево. Превышение даёт
`ENOSPC`:

```text
$ cat /proc/sys/user/max_user_namespaces /proc/sys/user/max_net_namespaces
54959
54959
```

Значение по умолчанию задаёт `fork_init()`: половина `max_threads`
(`/proc/sys/kernel/threads-max`, у нас 109919), так же, как
`RLIMIT_NPROC` для `init`. В новом user namespace все лимиты
выставляются в `INT_MAX`, но проверка в `inc_ucount()` идёт вверх по
всем родительским user namespace, поэтому лимиты предков продолжают
действовать.

## Создание и вход: `clone`, `unshare`, `setns`

### Три системных вызова

Процесс может оказаться в новом namespace тремя путями, и у каждого
своя роль.

1. **`clone()` и `clone3()` с флагами `CLONE_NEW*`** создают новый
   процесс сразу в новых namespace. Родитель остаётся где был. Так
   запускают контейнеры: runtime вызывает `clone()`, и потомок с
   первой инструкции живёт в своём мире.
2. **`unshare(flags)`** создаёт новые namespace для самого
   вызывающего процесса. Это удобно, когда процесс хочет сначала
   изолировать себя, а потом выполнить `exec`. Утилита `unshare(1)`
   устроена именно так: `unshare()`, затем `execve()` команды.
3. **`setns(fd, nstype)`** переводит вызывающий процесс в уже
   существующий namespace, на который указывает `fd` — открытый файл
   `/proc/<pid>/ns/<вид>` или (с Linux 5.8) pidfd процесса, тогда
   можно войти сразу в несколько его namespace. Так работают `nsenter`,
   `docker exec`, `ip netns exec`.

Все три пути сходятся в одних и тех же функциях `kernel/nsproxy.c`.

### `copy_namespaces()`: путь через `clone()`

При создании процесса `copy_process()` (см. главу 5) сначала
проверяет несовместимые сочетания флагов. Для namespace их три:

```c
// linux: kernel/fork.c
	/*
	 * Don't allow sharing the root directory with processes in a different
	 * namespace
	 */
	if ((clone_flags & (CLONE_NEWNS|CLONE_FS)) == (CLONE_NEWNS|CLONE_FS))
		return ERR_PTR(-EINVAL);

	if ((clone_flags & (CLONE_NEWUSER|CLONE_FS)) == (CLONE_NEWUSER|CLONE_FS))
		return ERR_PTR(-EINVAL);
...
	/*
	 * If the new process will be in a different pid or user namespace
	 * do not allow it to share a thread group with the forking task.
	 */
	if (clone_flags & CLONE_THREAD) {
		if ((clone_flags & (CLONE_NEWUSER | CLONE_NEWPID)) ||
		    (task_active_pid_ns(current) != nsp->pid_ns_for_children))
			return ERR_PTR(-EINVAL);
	}
```

- `CLONE_FS` означает общую с родителем `fs_struct` — корень, текущий
  каталог и umask. Корень и текущий каталог — это пары «mount,
  dentry», а mount принадлежат конкретному mount namespace. Если бы
  потомок в новом mount namespace делил `fs_struct` с родителем,
  один из них держал бы корень, указывающий в чужое дерево. Для user
  namespace запрет тот же по другой причине: иначе процесс с
  capability в новом user namespace мог бы через общий `chroot`
  повлиять на процесс снаружи.
- Поток (thread), то есть задача с `CLONE_THREAD`, не может оказаться
  в другом PID или user namespace, чем его группа потоков: у всех
  потоков группы должен быть один tgid в каждом namespace и одни права
  по отношению к ресурсам.

Затем `copy_process()` вызывает `copy_namespaces()`:

```c
// linux: kernel/nsproxy.c
int copy_namespaces(u64 flags, struct task_struct *tsk)
{
	struct nsproxy *old_ns = tsk->nsproxy;
	struct user_namespace *user_ns = task_cred_xxx(tsk, user_ns);
	struct nsproxy *new_ns;

	if (likely(!(flags & (CLONE_NEWNS | CLONE_NEWUTS | CLONE_NEWIPC |
			      CLONE_NEWPID | CLONE_NEWNET |
			      CLONE_NEWCGROUP | CLONE_NEWTIME)))) {
		if ((flags & CLONE_VM) ||
		    likely(old_ns->time_ns_for_children == old_ns->time_ns)) {
			get_nsproxy(old_ns);
			return 0;
		}
	} else if (!ns_capable(user_ns, CAP_SYS_ADMIN))
		return -EPERM;
...
	new_ns = create_new_namespaces(flags, tsk, user_ns, tsk->fs);
	if (IS_ERR(new_ns))
		return  PTR_ERR(new_ns);

	if ((flags & CLONE_VM) == 0)
		timens_on_fork(new_ns, tsk);

	nsproxy_ns_active_get(new_ns);
	tsk->nsproxy = new_ns;
	return 0;
}
```

Разберём по шагам.

1. `tsk` здесь — **новая** задача, у которой `nsproxy` пока скопирован
   из родителя. `user_ns` берётся из её учётных данных. Это важно:
   `copy_creds()` вызывается раньше `copy_namespaces()`, и если среди
   флагов был `CLONE_NEWUSER`, то `cred` потомка уже указывает на
   **новый** user namespace, в котором у потомка полный набор
   capability (функция `set_cred_user_ns()`, глава 22).
2. Быстрый путь: если ни одного флага `CLONE_NEW*` (кроме `CLONE_NEWUSER`,
   который обрабатывается в `cred`) нет, потомок просто получает ссылку
   на тот же `nsproxy`. Это случай подавляющего большинства `fork()`.
   Исключение — процесс, который сделал `unshare(CLONE_NEWTIME)`: его
   `time_ns_for_children` отличается от `time_ns`, и даже обычный
   `fork()` должен создать для потомка новый `nsproxy` с другим time
   namespace.
3. Иначе нужна capability `CAP_SYS_ADMIN` **в user namespace потомка**.
   Если потомок создаётся с `CLONE_NEWUSER`, это его собственный новый
   user namespace, где у него все capability, и проверка проходит
   у любого пользователя. Без `CLONE_NEWUSER` это user namespace
   родителя, и нужен настоящий `CAP_SYS_ADMIN`. Именно поэтому
   `unshare -U -n` работает без root, а `unshare -n` — нет.
4. `create_new_namespaces()` строит новый `nsproxy`, а
   `nsproxy_ns_active_get()` увеличивает активные счётчики всех его
   namespace.

`create_new_namespaces()` выглядит однообразно и этим интересна:

```c
// linux: kernel/nsproxy.c
	new_nsp = create_nsproxy();
	if (!new_nsp)
		return ERR_PTR(-ENOMEM);

	new_nsp->mnt_ns = copy_mnt_ns(flags, tsk->nsproxy->mnt_ns, user_ns, new_fs);
	if (IS_ERR(new_nsp->mnt_ns)) {
		err = PTR_ERR(new_nsp->mnt_ns);
		goto out_ns;
	}

	new_nsp->uts_ns = copy_utsname(flags, user_ns, tsk->nsproxy->uts_ns);
	if (IS_ERR(new_nsp->uts_ns)) {
		err = PTR_ERR(new_nsp->uts_ns);
		goto out_uts;
	}
...
	new_nsp->net_ns = copy_net_ns(flags, user_ns, tsk->nsproxy->net_ns);
	if (IS_ERR(new_nsp->net_ns)) {
		err = PTR_ERR(new_nsp->net_ns);
		goto out_net;
	}
```

Каждая функция `copy_*()` получает все флаги и сама решает: если её
флага нет, она возвращает старый namespace с увеличенным счётчиком
ссылок, если есть — создаёт новый, принадлежащий `user_ns`. Порядок
вызовов фиксирован: mount, UTS, IPC, PID, cgroup, network, time. Он
важен для отката: при ошибке на любом шаге метки `out_*` освобождают
уже созданное в обратном порядке. Свой порядок есть и у создания
внутри `copy_process()`: user namespace создаётся в `copy_creds()`
**раньше** всех остальных, поэтому они получают его как владельца.
Это и есть механизм владения: каждый новый namespace запоминает
`user_ns`, переданный сюда, в своём поле `user_ns` (у `struct net` —
`net->user_ns`), и все проверки прав внутри него идут относительно
этого владельца.

### `unshare()`: новые namespace для себя

`unshare()` решает ту же задачу для работающего процесса, и поэтому
сложнее: менять приходится не заготовку новой задачи, а `current`.

```c
// linux: kernel/fork.c
	/*
	 * If unsharing a user namespace must also unshare the thread group
	 * and unshare the filesystem root and working directories.
	 */
	if (unshare_flags & CLONE_NEWUSER)
		unshare_flags |= CLONE_THREAD | CLONE_FS;
...
	/*
	 * If unsharing namespace, must also unshare filesystem information.
	 */
	if (unshare_flags & CLONE_NEWNS)
		unshare_flags |= CLONE_FS;
...
	err = unshare_fs(unshare_flags, &new_fs);
	if (err)
		goto bad_unshare_out;
	err = unshare_fd(unshare_flags, &new_fd);
	if (err)
		goto bad_unshare_cleanup_fs;
	err = unshare_userns(unshare_flags, &new_cred);
	if (err)
		goto bad_unshare_cleanup_fd;
	err = unshare_nsproxy_namespaces(unshare_flags, &new_nsproxy,
					 new_cred, new_fs);
```

- Те же ограничения, что и в `clone()`, здесь выражены не запретом,
  а неявным добавлением флагов. `CLONE_NEWUSER` требует собственной
  `fs_struct` и одиночной группы потоков; `CLONE_THREAD` в `unshare()`
  означает «у меня не должно быть других потоков», и проверка
  `check_unshare_flags()` вернёт `EINVAL` многопоточному процессу.
  Поэтому многопоточная программа (например, на Go с её рантаймом)
  не может сделать `unshare(CLONE_NEWUSER)`, и runtime на Go вынуждены
  делать это в отдельном однопоточном процессе на C до запуска
  рантайма.
- Порядок тот же, что в `clone()`: сначала `unshare_userns()` готовит
  новые учётные данные с новым user namespace, затем
  `unshare_nsproxy_namespaces()` создаёт остальные namespace с
  владельцем из **новых** `cred`. Поэтому один вызов
  `unshare(CLONE_NEWUSER | CLONE_NEWNET)` от обычного пользователя
  проходит: проверка `CAP_SYS_ADMIN` идёт уже в новом user namespace.
- Всё готовится заранее, а применяется в конце одним блоком:
  `switch_task_namespaces()` подменяет `current->nsproxy`,
  `commit_creds()` устанавливает новые `cred`. До этой точки любая
  ошибка откатывается без следов.

У `unshare()` есть одна асимметрия, к которой мы ещё вернёмся:
`CLONE_NEWPID` и `CLONE_NEWTIME` не меняют namespace самого процесса.
Они меняют только `pid_ns_for_children` и `time_ns_for_children`
в `nsproxy`, и в новом namespace окажутся потомки. Именно поэтому
команда `unshare --pid` бесполезна без `--fork`.

### `setns()`: войти в существующий namespace

`setns()` — обратная операция. Ядро 7.0 принимает два вида
дескриптора:

```c
// linux: kernel/nsproxy.c
SYSCALL_DEFINE2(setns, int, fd, int, flags)
{
	CLASS(fd, f)(fd);
	struct ns_common *ns = NULL;
	struct nsset nsset = {};
	int err = 0;

	if (fd_empty(f))
		return -EBADF;

	if (proc_ns_file(fd_file(f))) {
		ns = get_proc_ns(file_inode(fd_file(f)));
		if (flags && (ns->ns_type != flags))
			err = -EINVAL;
		flags = ns->ns_type;
	} else if (!IS_ERR(pidfd_pid(fd_file(f)))) {
		err = check_setns_flags(flags);
	} else {
		err = -EINVAL;
	}
	if (err)
		goto out;

	err = prepare_nsset(flags, &nsset);
	if (err)
		goto out;

	if (proc_ns_file(fd_file(f)))
		err = validate_ns(&nsset, ns);
	else
		err = validate_nsset(&nsset, pidfd_pid(fd_file(f)));
	if (!err) {
		commit_nsset(&nsset);
		perf_event_namespaces(current);
	}
	put_nsset(&nsset);
out:
	return err;
}
```

1. Если `fd` — файл nsfs, namespace берётся из его inode. Аргумент
   `flags` в этом случае необязателен и служит проверкой: если он
   задан и не совпадает с видом, вызов вернёт `EINVAL`. Это защита
   от ошибок вида «думали, что передаём network namespace, а передали
   mount».
2. Если `fd` — pidfd, `flags` — маска видов, в которые нужно войти
   все сразу. Это атомарная операция: либо процесс войдёт во все
   namespace цели, либо ни в один. С отдельными файлами атомарности
   нет: `nsenter` делает несколько `setns()` подряд, и между ними
   процесс находится в промежуточном состоянии.
3. `prepare_nsset()` создаёт **новый** `nsproxy` — копию текущего — и,
   если среди видов есть user namespace, копию `cred`. Все изменения
   делаются в этой заготовке.
4. `validate_ns()` вызывает `ops->install()` нужного вида. Обработчик
   проверяет права и подменяет указатель в заготовке. Для UTS он
   такой:

```c
// linux: kernel/utsname.c
static int utsns_install(struct nsset *nsset, struct ns_common *new)
{
	struct nsproxy *nsproxy = nsset->nsproxy;
	struct uts_namespace *ns = to_uts_ns(new);

	if (!ns_capable(ns->user_ns, CAP_SYS_ADMIN) ||
	    !ns_capable(nsset->cred->user_ns, CAP_SYS_ADMIN))
		return -EPERM;

	get_uts_ns(ns);
	put_uts_ns(nsproxy->uts_ns);
	nsproxy->uts_ns = ns;
	return 0;
}
```

   Проверок две: `CAP_SYS_ADMIN` относительно владельца **целевого**
   namespace (то есть право администрировать то, куда входим) и
   относительно **своего** user namespace (право менять собственные
   namespace). Обычному пользователю поэтому нельзя войти даже
   в собственный UTS namespace. У mount namespace требований больше:
   `mntns_install()` дополнительно требует `CAP_SYS_CHROOT`, потому что
   вход меняет корень процесса, и отказывает, если `fs_struct` делится
   с другими задачами.
5. `commit_nsset()` — точка невозврата. Сначала `commit_creds()` для
   user namespace, затем для mount namespace устанавливаются корень и
   текущий каталог, для IPC — сбрасываются отмены семафоров System V
   (`exit_sem()`), для time — подменяется страница vDSO, и наконец
   `switch_task_namespaces()` ставит новый `nsproxy`.

Порядок проверок в `validate_nsset()` для pidfd — user, mount, UTS,
IPC, PID, cgroup, network, time — повторяет порядок создания: сначала
входим в user namespace цели, и все следующие проверки `ns_capable()`
идут уже с новыми учётными данными, где у нас могут быть права на
namespace, которыми этот user namespace владеет.

`setns()` в PID namespace, как и `unshare(CLONE_NEWPID)`, меняет только
`pid_ns_for_children`: сам процесс не может сменить свой номер. Поэтому
`nsenter --pid` после `setns()` делает `fork()`, и в целевом PID
namespace оказывается уже потомок. Кроме того, `pidns_install()`
разрешает войти только в свой PID namespace или в его потомков:
процесс не может «выбраться» в родительский PID namespace.

### Права в нашем контейнере

Посмотрим, что из этого получается в нашем окружении. Программа
`nsexec` из примеров — маленький аналог `unshare(1)`, построенный на
`clone()`:

```c
{{#include ../../examples/23-namespaces-cgroups/nsexec.c:clone}}
```

Родитель вызывает `clone()` с собранными флагами и, если среди них
`CLONE_NEWUSER`, записывает отображения uid и gid потомка (что это
такое, разберём в следующем разделе). Потомок тем временем ждёт:

```c
{{#include ../../examples/23-namespaces-cgroups/nsexec.c:child}}
```

Пока родитель не закрыл свой конец pipe, `read()` в потомке
блокируется. Это необходимо: до записи `uid_map` uid потомка в новом
user namespace не отображён, и `sethostname()` или `mount()` выполнялись
бы от имени «никого». Затем потомок меняет имя хоста, при
необходимости делает все точки монтирования приватными (зачем —
в разделе о mount namespace), монтирует новый `/proc` и выполняет
команду. В нашем контейнере:

```text
$ ./build/nsexec -- echo hi
hi
$ ./build/nsexec -u -- hostname
clone: Operation not permitted
$ ./build/nsexec -U -- id
clone: Operation not permitted
$ strace -e trace=unshare unshare --uts --ipc hostname
unshare(CLONE_NEWUTS|CLONE_NEWIPC)      = -1 EPERM (Operation not permitted)
unshare: unshare failed: Operation not permitted
+++ exited with 1 +++
```

Без флагов `nsexec` — обычный `fork()` и `exec()`. С `-u` (новый UTS)
отказ ожидаем по двум причинам: его дало бы и само ядро — у нас нет
`CAP_SYS_ADMIN` в user namespace, которому принадлежит наш UTS
namespace (проверка шага 3 в `copy_namespaces()`), — но раньше,
ещё на входе в системный вызов, его даёт seccomp. С `-U` ядро само по
себе разрешило бы создание: для `CLONE_NEWUSER` capability не нужны.
Здесь отказ приходит только от seccomp-фильтра Docker, который, как мы видели в главе 22, не пропускает
`clone()` и `unshare()` с флагами namespace без `CAP_SYS_ADMIN`. На
обычной машине с Ubuntu вызов дойдёт до ядра и пройдёт ещё два
ограничения. Первое — sysctl `kernel.unprivileged_userns_clone`
(патч Ubuntu и Debian, его нет в ванильном ядре): при значении 0
`copy_process()` и `ksys_unshare()` требуют `CAP_SYS_ADMIN` для
`CLONE_NEWUSER`. Второе — LSM-хук `userns_create`, через который
AppArmor ограничивает непривилегированные user namespace (глава 22).

### `listns()` и идентификаторы

Долгое время единственным способом найти все namespace системы был
обход `/proc/*/ns` — так работает `lsns`. Он не находит namespace,
в которых нет ни одного процесса, но которые держит bind mount или
открытый file descriptor. Ядро 6.19 добавило системный вызов
`listns(req, ids, nr, flags)`: он возвращает массив 64-битных `ns_id`,
отфильтрованных по виду (`req->ns_type`) и по владельцу
(`req->user_ns_id`), и позволяет продолжить обход с последнего
полученного идентификатора. В 7.0 правило видимости простое
(`may_list_ns()` в `kernel/nstree.c`): процесс видит namespace, в
которых находится сам, а все остальные — только с `CAP_SYS_ADMIN`
в начальном user namespace и только из начального PID namespace
(функция `may_see_all_namespaces()` в `kernel/nscommon.c`). Открыть namespace
по идентификатору можно через `open_by_handle_at()` с file handle
`struct nsfs_file_handle`. Всё это держится на деревьях `ns_tree`
из `struct ns_common`, которые мы видели выше.

## User namespace

### Внутренние и видимые идентификаторы

User namespace решает задачу, которая на первый взгляд противоречива:
дать процессу права root внутри контейнера и не дать ему ни одной
привилегии снаружи. Решение начинается с того, что ядро различает
два вида идентификаторов пользователя. Внутри ядра uid хранится в типе
`kuid_t` — «kernel uid»: это глобальный номер в начальном user
namespace, единый для всей системы. Именно `kuid_t` записан в
`cred->euid`, в `inode->i_uid`, в объектах IPC. Число, которое видит
процесс в `getuid()` или `stat()`, — это `uid_t`, номер **в каком-то
user namespace**. Перевод между ними делают две функции, которые мы
упоминали в главе 22:

```c
// linux: kernel/user_namespace.c
kuid_t make_kuid(struct user_namespace *ns, uid_t uid)
{
	/* Map the uid to a global kernel uid */
	return KUIDT_INIT(map_id_down(&ns->uid_map, uid));
}
```

`make_kuid()` переводит «вниз», от номера в namespace к глобальному;
ей пользуются системные вызовы, получающие uid от процесса:
`setuid()`, `chown()`. Обратная `from_kuid()` переводит «вверх», от
глобального к номеру в namespace, и нужна при выдаче uid процессу.
Если номер не отображается, `make_kuid()` возвращает `INVALID_UID`,
и вызов завершается ошибкой `EINVAL`, а `from_kuid_munged()` (её
используют `stat()` и `getuid()`, которые не могут вернуть ошибку
из-за uid) подставляет `overflowuid` — 65534, пользователь `nobody`.

Отображение задаётся таблицей отрезков:

```c
// linux: include/linux/user_namespace.h
#define UID_GID_MAP_MAX_BASE_EXTENTS 5
#define UID_GID_MAP_MAX_EXTENTS 340

struct uid_gid_extent {
	u32 first;
	u32 lower_first;
	u32 count;
};

struct uid_gid_map { /* 64 bytes -- 1 cache line */
	union {
		struct {
			struct uid_gid_extent extent[UID_GID_MAP_MAX_BASE_EXTENTS];
			u32 nr_extents;
		};
		struct {
			struct uid_gid_extent *forward;
			struct uid_gid_extent *reverse;
		};
	};
};
```

Отрезок `{first, lower_first, count}` означает: номера
`first … first+count-1` в этом namespace соответствуют номерам
`lower_first … lower_first+count-1`. В пользовательском интерфейсе
`lower_first` — номер в **родительском** namespace, но при установке
ядро сразу переводит его в глобальный, так что в структуре хранится
уже `kuid_t`. Благодаря этому перевод не зависит от глубины вложенности:
один поиск по одной таблице, а не цепочка через всех предков.

Пять отрезков помещаются прямо в структуру, и вся она занимает одну
кэш-линию; поиск — линейный проход:

```c
// linux: kernel/user_namespace.c
static u32 map_id_range_down(struct uid_gid_map *map, u32 id, u32 count)
{
	struct uid_gid_extent *extent;
	unsigned extents = map->nr_extents;
	smp_rmb();

	if (extents <= UID_GID_MAP_MAX_BASE_EXTENTS)
		extent = map_id_range_down_base(extents, map, id, count);
	else
		extent = map_id_range_down_max(extents, map, id, count);

	/* Map the id or note failure */
	if (extent)
		id = (id - extent->first) + extent->lower_first;
	else
		id = (u32) -1;

	return id;
}
```

Если отрезков больше пяти (до 340), ядро выделяет два отсортированных
массива — `forward` по `first` для перевода вниз и `reverse` по
`lower_first` для перевода вверх — и ищет двоичным поиском. `smp_rmb()`
стоит в паре с `smp_wmb()` в коде записи отображения: таблица
записывается один раз, сначала содержимое, затем `nr_extents`, и
читатель, увидевший ненулевое число отрезков, обязан увидеть и сами
отрезки (memory barrier, см. главу 12). Это позволяет читать
отображение без блокировок (lock) на каждом `stat()`.

Отображение видно в `/proc/<pid>/uid_map` в том же формате из трёх
чисел, только `lower_first` показан относительно user namespace
читающего процесса. В нашем контейнере:

```text
$ cat /proc/self/uid_map /proc/self/gid_map
         0          0 4294967295
         0          0 4294967295
```

Это отображение начального user namespace: все 2³²−1 номеров
отображаются сами в себя (номер `4294967295`, то есть `(u32)-1`,
зарезервирован как недействительный). Ещё одно подтверждение того,
что Docker оставил нас в начальном user namespace.

### Запись `uid_map`: кто и что может отобразить

Новый user namespace создаётся с **пустыми** отображениями. Пока они
пусты, ни один uid не отображён: процесс внутри видит себя как 65534,
а `setuid()` невозможен. Отображение записывается в
`/proc/<pid>/uid_map` и `/proc/<pid>/gid_map` ровно один раз,
одной операцией `write()`, и потом не меняется. Функция `map_write()`
разбирает текст, а решение о том, разрешено ли такое отображение,
принимает `new_idmap_permitted()`:

```c
// linux: kernel/user_namespace.c
static bool new_idmap_permitted(const struct file *file,
				struct user_namespace *ns, int cap_setid,
				struct uid_gid_map *new_map)
{
	const struct cred *cred = file->f_cred;

	if (cap_setid == CAP_SETUID && !verify_root_map(file, ns, new_map))
		return false;

	/* Don't allow mappings that would allow anything that wouldn't
	 * be allowed without the establishment of unprivileged mappings.
	 */
	if ((new_map->nr_extents == 1) && (new_map->extent[0].count == 1) &&
	    uid_eq(ns->owner, cred->euid)) {
		u32 id = new_map->extent[0].lower_first;
		if (cap_setid == CAP_SETUID) {
			kuid_t uid = make_kuid(ns->parent, id);
			if (uid_eq(uid, cred->euid))
				return true;
		} else if (cap_setid == CAP_SETGID) {
			kgid_t gid = make_kgid(ns->parent, id);
			if (!(ns->flags & USERNS_SETGROUPS_ALLOWED) &&
			    gid_eq(gid, cred->egid))
				return true;
		}
	}

	/* Allow anyone to set a mapping that doesn't require privilege */
	if (!cap_valid(cap_setid))
		return true;

	/* Allow the specified ids if we have the appropriate capability
	 * (CAP_SETUID or CAP_SETGID) over the parent user namespace.
	 * And the opener of the id file also has the appropriate capability.
	 */
	if (ns_capable(ns->parent, cap_setid) &&
	    file_ns_capable(file, ns->parent, cap_setid))
		return true;

	return false;
}
```

Правил два, и они точно отражают смысл user namespace.

- **Без привилегий** можно отобразить ровно один номер — свой
  собственный. Условие: один отрезок длины 1, создатель namespace
  (`ns->owner`) — тот, кто пишет (`cred->euid`), и отображаемый номер
  в родительском namespace равен его `euid`. Такое отображение не даёт
  ничего нового: «root внутри» — это тот же пользователь снаружи, и
  к файлам хоста он обращается с теми же правами, что и раньше.
  Обратим внимание, что проверяются учётные данные **открывшего файл**
  (`file->f_cred`), а не пишущего: так ядро защищается от передачи
  открытого file descriptor более привилегированному процессу, который
  запишет туда что-то за нас.
- **С привилегиями** можно отобразить произвольные диапазоны, но для
  этого нужна `CAP_SETUID` (для `gid_map` — `CAP_SETGID`) в
  **родительском** user namespace, причём и у пишущего, и у открывшего.
  Это то же право, которое нужно, чтобы сделать `setuid()` на любой из
  этих номеров снаружи. Отображение, таким образом, не позволяет
  получить доступ к uid, на которые у нас и так не было бы права.

На втором правиле построены rootless-контейнеры. Обычный пользователь
не имеет `CAP_SETUID`, но в системе есть setuid-программы `newuidmap`
и `newgidmap` из пакета shadow (uidmap). Они читают `/etc/subuid`
и `/etc/subgid`, где администратор выделил пользователю диапазон
подчинённых uid, например `alice:100000:65536`, и записывают
в `uid_map` процесса отображение вида `0 1000 1` плюс
`1 100000 65536`. Внутри контейнера появляются 65537 разных
пользователей: root — это сам `alice`, а остальные — номера 100000 и
выше, которые на хосте никому не принадлежат.

`verify_root_map()` добавляет ещё одно условие, появившееся в 5.12:
если отображение включает uid 0 родителя (`lower_first == 0`), то
создатель namespace должен был иметь `CAP_SETFCAP`. Причина — file
capabilities версии 3 (глава 22): root внутри user namespace может
записать в xattr файла capability с `rootid` своего namespace, и если
этот namespace отображает настоящий uid 0, такой файл давал бы
capability и на хосте.

Наконец, в начале `map_write()` стоит проверка
`file_ns_capable(file, map_ns, CAP_SYS_ADMIN)`: писать отображение
может только тот, у кого есть `CAP_SYS_ADMIN` в **самом** новом
namespace. Обычно это его создатель (который получил там полный набор)
или процесс в родительском namespace — capability в родителе действуют
во всех потомках.

### `setgroups` и отрицательные права групп

Для `gid_map` у непривилегированного отображения есть дополнительное
условие: `!(ns->flags & USERNS_SETGROUPS_ALLOWED)`. Перед записью
`gid_map` процесс обязан записать `deny` в `/proc/<pid>/setgroups`, и
после этого вызов `setgroups()` в этом namespace запрещён навсегда.
Зачем?

Права группы в UNIX могут быть **отрицательными**. Файл с режимом
`0604`, принадлежащий группе `students`, читается всеми, кроме членов
`students`: как мы видели в главе 22, `acl_permission_check()` выбирает
одну тройку битов — для группы, если пользователь в ней состоит, — и не
смотрит на остальные. Обычный пользователь не может выйти из своих
дополнительных групп: это делает только `setgroups()`, требующий
`CAP_SETGID`. Но в собственном user namespace у пользователя
`CAP_SETGID` есть. Если бы он мог вызвать там `setgroups([])`, то
сбросил бы `students` и прочитал файл, который администратор от него
закрыл. Запрет `setgroups()` закрывает эту дыру: процесс сохраняет
все свои дополнительные группы (внутри они видны как 65534,
`nogroup`), и отрицательные права продолжают действовать. Эта уязвимость
(CVE-2014-8989) и привела к появлению файла `setgroups` в Linux 3.19.

Программа `nsexec` делает всё в правильном порядке: `uid_map`, затем
`setgroups`, затем `gid_map`. На обычной машине результат такой:

```text
$ ./build/nsexec -U -- sh -c 'id; cat /proc/self/uid_map /proc/self/setgroups'
uid=0(root) gid=0(root) groups=0(root),65534(nogroup)
         0       1000          1
deny
$ ./build/nsexec -U -- ls -ln /etc/shadow /tmp/mine
-rw-r----- 1 65534 65534 1123 Nov 30 10:02 /etc/shadow
-rw-r--r-- 1     0     0    0 Dec 26 11:40 /tmp/mine
```

Внутри мы root, но `/etc/shadow`, принадлежащий настоящему root,
показан как принадлежащий 65534: глобальный uid 0 в нашем namespace не
отображён. А собственный файл пользователя 1000 показан как
принадлежащий uid 0. Прочитать `/etc/shadow` мы не сможем: в DAC
сравниваются `kuid_t`, наш `fsuid` — глобальный 1000, а обход DAC
через `CAP_DAC_OVERRIDE` в `capable_wrt_inode_uidgid()` разрешён только
для файлов, владелец которых отображён в наш namespace.

### Создание и иерархия

User namespace создаётся в `create_user_ns()` (из `copy_creds()` при
`clone()` или из `unshare_userns()`):

```c
// linux: kernel/user_namespace.c
int create_user_ns(struct cred *new)
{
	struct user_namespace *ns, *parent_ns = new->user_ns;
	kuid_t owner = new->euid;
	kgid_t group = new->egid;
	struct ucounts *ucounts;
	int ret, i;

	ret = -ENOSPC;
	if (parent_ns->level > 32)
		goto fail;

	ucounts = inc_user_namespaces(parent_ns, owner);
	if (!ucounts)
		goto fail;

	/*
	 * Verify that we can not violate the policy of which files
	 * may be accessed that is specified by the root directory,
	 * by verifying that the root directory is at the root of the
	 * mount namespace which allows all files to be accessed.
	 */
	ret = -EPERM;
	if (current_chrooted())
		goto fail_dec;

	/* The creator needs a mapping in the parent user namespace
	 * or else we won't be able to reasonably tell userspace who
	 * created a user_namespace.
	 */
	ret = -EPERM;
	if (!kuid_has_mapping(parent_ns, owner) ||
	    !kgid_has_mapping(parent_ns, group))
		goto fail_dec;

	ret = security_create_user_ns(new);
	if (ret < 0)
		goto fail_dec;
...
	/* Leave the new->user_ns reference with the new user namespace. */
	ns->parent = parent_ns;
	ns->level = parent_ns->level + 1;
	ns->owner = owner;
	ns->group = group;
```

- Вложенность ограничена 32 уровнями — тот же предел, что у PID
  namespace. Каждый уровень удлиняет цепочки проверок
  `cap_capable()` и `in_userns()`, и без предела можно было бы
  заставить ядро обходить сколь угодно длинный список.
- **Процессу в `chroot` создавать user namespace нельзя.** В новом
  namespace он получил бы `CAP_SYS_CHROOT` и мог бы выйти из `chroot`
  классическим приёмом с вложенным `chroot`. Ядро требует, чтобы корень
  процесса совпадал с корнем его mount namespace.
- Создатель должен быть отображён в родителе, иначе нельзя было бы
  сказать, кто владелец (`NS_GET_OWNER_UID` вернул бы ничего).
- `security_create_user_ns()` — тот самый LSM-хук `userns_create`.
- `owner` и `group` запоминаются: по `owner` правило
  непривилегированного отображения узнаёт создателя, а
  `cap_capable()` даёт владельцу capability над namespace даже из
  родителя («создатель namespace имеет в нём всё», глава 22).

Из этих полей складывается иерархия: `parent` образует дерево user
namespace с корнем `init_user_ns`, а каждый namespace другого вида
ссылается на своего владельца из этого дерева. Проверка
`ns_capable(ns->user_ns, CAP_X)` для ресурса поднимается от user
namespace задачи вверх по `parent` и разрешает операцию, если по
пути встретился владелец ресурса, а у задачи там нужная capability.

Войти в user namespace через `setns()` можно только при наличии
`CAP_SYS_ADMIN` в нём, и `userns_install()` запрещает «вход» в свой же
текущий user namespace: иначе повторный вход давал бы полный набор
capability процессу, который их уже сбросил. Однопоточность и
собственная `fs_struct` требуются по тем же причинам, что и в
`unshare()`.

### Файловые системы и idmapped mounts

Монтировать в своём user namespace можно только файловые системы
с флагом `FS_USERNS_MOUNT` (proc, sysfs, tmpfs, devpts, overlayfs,
FUSE и некоторые другие; см. главу 14 и главу 22): их содержимое
либо создаётся ядром, либо полностью контролируется пользователем, и
злонамеренный образ диска не может обрушить ядро. У суперблока такой
файловой системы поле `s_user_ns` указывает на user namespace,
в котором её смонтировали, и uid файлов на ней переводятся
относительно этого namespace.

Для обычных дисковых файловых систем у rootless-контейнеров долго
оставалась проблема: образ контейнера лежит на диске хоста с uid,
сдвинутыми на 100000, и при каждом запуске с другим диапазоном
пришлось бы рекурсивно делать `chown`. Linux 5.12 добавил **idmapped
mounts**: `mount_setattr()` с атрибутом `MOUNT_ATTR_IDMAP` привязывает
к отдельной точке монтирования (а не ко всей файловой системе)
отображение из user namespace. Владелец файла на диске остаётся
прежним, а при каждом обращении через этот mount uid переводятся
по отображению (структура `mnt_idmap`, которую мы видели в главе 14
в аргументах `inode_permission()`). Создать такой mount может только
тот, у кого есть `CAP_SYS_ADMIN` относительно `s_user_ns` суперблока
(функция `can_idmap_mount()` в `fs/namespace.c`), то есть для дисков
хоста — root, обычно сам контейнерный runtime.

## PID namespace

### Номер на каждом уровне

PID namespace даёт группе процессов собственную нумерацию, которая
начинается с 1. В отличие от UTS или IPC, эти namespace образуют
иерархию: каждый новый PID namespace — потомок того, в котором его
создали, и процессы потомка **видны** во всех предках, каждый под своим
номером. Процесс, который внутри контейнера считает себя PID 1,
на хосте имеет, скажем, номер 48213, а если контейнер запущен внутри
другого контейнера — ещё и третий номер на промежуточном уровне. Из
дочернего namespace родительский не виден: для процесса в контейнере
процессов хоста не существует.

Поэтому ядро хранит у процесса не число, а объект `struct pid`
с массивом номеров по уровням (мы уже видели его в главе 5):

```c
// linux: include/linux/pid.h
struct upid {
	int nr;
	struct pid_namespace *ns;
};
```

`struct pid` заканчивается массивом `struct upid numbers[]` длиной
`level + 1`: элемент 0 — номер в начальном namespace, последний —
в самом глубоком. Функция `pid_nr_ns(pid, ns)` выбирает элемент
`numbers[ns->level]` и проверяет, что он относится именно к `ns`;
системные вызовы вроде `getpid()` вызывают её с PID namespace
вызывающей задачи (суффикс `_vnr` в `task_tgid_vnr()`). Отсюда же
ограничение `MAX_PID_NS_LEVEL`, равное 32: длина массива определяет
размер объекта, и для каждого уровня ядро заводит отдельный
slab-кэш `struct pid` нужного размера (`create_pid_cachep()`).

Сам namespace описывает структура `struct pid_namespace`:

```c
// linux: include/linux/pid_namespace.h
struct pid_namespace {
	struct idr idr;
	struct rcu_head rcu;
	unsigned int pid_allocated;
...
	struct task_struct *child_reaper;
	struct kmem_cache *pid_cachep;
	unsigned int level;
	int pid_max;
	struct pid_namespace *parent;
...
	struct user_namespace *user_ns;
	struct ucounts *ucounts;
	int reboot;	/* group exit code if this pidns was rebooted */
	struct ns_common ns;
	struct work_struct	work;
} __randomize_layout;
```

- `idr` — отображение «номер → `struct pid`» для этого namespace. У
  каждого namespace своё, поэтому номера в разных namespace независимы.
- `pid_allocated` — число выданных номеров плюс флаг `PIDNS_ADDING`
  (старший бит), который снимается, когда namespace умирает и новые
  процессы в нём больше создавать нельзя.
- `child_reaper` — init этого namespace: задача, которая усыновляет
  осиротевшие процессы (см. главу 2 и главу 5).
- `level` и `parent` задают положение в иерархии, `user_ns` —
  владельца.
- `pid_max` — с недавних версий свой у каждого namespace
  (`/proc/sys/kernel/pid_max` внутри контейнера показывает и меняет
  предел именно для него).

### `alloc_pid()`: номера на всех уровнях сразу

При создании процесса `alloc_pid()` выделяет номер на каждом уровне,
от самого глубокого namespace к начальному:

```c
// linux: kernel/pid.c
	for (tmp = ns, i = ns->level; i >= 0;) {
		int tid = set_tid[ns->level - i];

		if (tid) {
			nr = idr_alloc(&tmp->idr, NULL, tid,
				       tid + 1, GFP_ATOMIC);
...
		} else {
			int pid_min = 1;
			/*
			 * init really needs pid 1, but after reaching the
			 * maximum wrap back to RESERVED_PIDS
			 */
			if (idr_get_cursor(&tmp->idr) > RESERVED_PIDS)
				pid_min = RESERVED_PIDS;

			/*
			 * Store a null pointer so find_pid_ns does not find
			 * a partially initialized PID (see below).
			 */
			nr = idr_alloc_cyclic(&tmp->idr, NULL, pid_min,
					      pid_max[ns->level - i], GFP_ATOMIC);
			if (nr == -ENOSPC)
				nr = -EAGAIN;
		}
...
		pid->numbers[i].nr = nr;
		pid->numbers[i].ns = tmp;
		tmp = tmp->parent;
		i--;
		retried_preload = false;
	}
```

1. Цикл идёт от `ns` (namespace, в котором создаётся процесс: это
   `pid_ns_for_children` родителя) вверх по `parent` до уровня 0. На
   каждом уровне берётся следующий свободный номер в `idr` этого
   уровня по кругу (`idr_alloc_cyclic()`), начиная с 1 для нового
   namespace. Поэтому первый процесс нового PID namespace получает
   номер 1 и становится его init.
2. После переполнения номера начинаются не с 1, а с `RESERVED_PIDS`
   (300): маленькие номера обычно заняты системными службами, и их
   повторное использование путало бы людей и скрипты.
3. `set_tid` — массив номеров, который можно передать в `clone3()`
   (поле `set_tid`), чтобы получить **заданный** номер на каждом
   уровне. Это нужно CRIU для восстановления процесса после миграции
   с тем же PID; требуется `CAP_CHECKPOINT_RESTORE` в соответствующем
   user namespace.
4. В `idr` сначала записывается `NULL`, а настоящий указатель
   (`idr_replace()`) — только после того, как номера выданы на всех
   уровнях. Иначе `find_pid_ns()` мог бы найти наполовину созданный
   объект.

После цикла `alloc_pid()` проверяет флаг `PIDNS_ADDING`. Если init
namespace уже умер, создание процесса в нём заканчивается ошибкой
`ENOMEM` — исторически сложившийся и задокументированный код, как
признаёт комментарий в исходнике.

В `/proc/<pid>/status` номера процесса показаны по уровням в строках
`NSpid`, `NStgid`, `NSpgid`, `NSsid` — начиная с уровня того PID
namespace, к которому принадлежит смонтированный procfs:

```text
$ grep '^NS' /proc/self/status
NStgid:	218172
NSpid:	218172
NSpgid:	218172
NSsid:	218164
```

У нас по одному номеру: наш `/proc` смонтирован в PID namespace
контейнера, и уровни выше него для нас невидимы. На хосте для того же
процесса строка `NSpid` содержала бы два номера — хоста и контейнера.

### `pid_for_children` и первый процесс

Как мы уже знаем, `unshare(CLONE_NEWPID)` не перемещает вызывающий
процесс: номер выдан ему при создании, и заменить его нельзя.
Меняется только `nsproxy->pid_ns_for_children`, что видно в
`/proc/self/ns/pid_for_children`. Первый же потомок окажется в новом
namespace с номером 1:

```text
# unshare --pid sh -c 'echo $$; sh -c "echo \$\$"; true'
4977
1
# unshare --pid --fork --mount-proc ps -o pid,ppid,comm
    PID    PPID COMMAND
      1       0 ps
```

В первой команде оболочка `sh`, запущенная `unshare`, сама осталась
в старом namespace (номер 4977), а её потомок стал первым процессом
нового (завершающий `true` не даёт оболочке заменить себя последней
командой через `exec`). Во второй `--fork` делает это явно: `unshare` после вызова
делает `fork()`, и команда получает номер 1. `--mount-proc` нужен
потому, что `ps` читает `/proc`, а procfs показывает процессы того
PID namespace, в котором его смонтировали; без нового монтирования
`ps` увидел бы все процессы хоста. Родитель первого процесса находится
вне namespace, поэтому `getppid()` возвращает 0 (функция
`pid_nr_ns()` для невидимого процесса возвращает 0).

Функция `copy_pid_ns()` запрещает одну ловушку:

```c
// linux: kernel/pid_namespace.c
struct pid_namespace *copy_pid_ns(u64 flags,
	struct user_namespace *user_ns, struct pid_namespace *old_ns)
{
	if (!(flags & CLONE_NEWPID))
		return get_pid_ns(old_ns);
	if (task_active_pid_ns(current) != old_ns)
		return ERR_PTR(-EINVAL);
	return create_pid_namespace(user_ns, old_ns);
}
```

`old_ns` здесь — `pid_ns_for_children`. Если процесс уже сделал
`unshare(CLONE_NEWPID)`, его `pid_ns_for_children` отличается от
собственного namespace, и второй `unshare(CLONE_NEWPID)` до `fork()`
вернёт `EINVAL`: иначе между процессом и его потомками образовался бы
пустой уровень иерархии без init.

### Init namespace

Первый процесс namespace — особый. При его создании
`copy_process()` выполняет:

```c
// linux: kernel/fork.c
			if (is_child_reaper(pid)) {
				ns_of_pid(pid)->child_reaper = p;
				p->signal->flags |= SIGNAL_UNKILLABLE;
			}
```

Отсюда три свойства init контейнера, которые мы частично разобрали
в главе 2 для init системы.

1. **Усыновление.** Осиротевшие процессы внутри namespace переходят
   не к init хоста, а к `child_reaper` своего namespace (если по пути
   нет subreaper). Init обязан вызывать `wait()`, иначе в контейнере
   копятся зомби. Обычная оболочка или веб-сервер в роли PID 1 этого
   не делают, поэтому существуют `tini` и `docker run --init`.
2. **Защита от сигналов.** Флаг `SIGNAL_UNKILLABLE` означает, что
   сигналы, для которых у init нет обработчика, отбрасываются, если
   они пришли изнутри namespace. `kill -9 1` внутри контейнера ничего
   не делает. Но из родительского namespace `SIGKILL` и `SIGSTOP`
   доставляются: `docker kill` работает. Остальные сигналы снаружи
   тоже игнорируются init без обработчика: поэтому `docker stop`
   у процесса, который не установил обработчик `SIGTERM`, ждёт десять
   секунд и шлёт `SIGKILL`.
3. **Смерть init — смерть namespace.** Когда init завершается, ядро
   убивает всех остальных.

Третье свойство реализует `zap_pid_ns_processes()`, которую вызывает
`find_child_reaper()` в `kernel/exit.c`, когда умирающий процесс
оказывается последним потоком `child_reaper`:

```c
// linux: kernel/pid_namespace.c
	/* Don't allow any more processes into the pid namespace */
	disable_pid_allocation(pid_ns);

	/*
	 * Ignore SIGCHLD causing any terminated children to autoreap.
	 * This speeds up the namespace shutdown, plus see the comment
	 * below.
	 */
	spin_lock_irq(&me->sighand->siglock);
	me->sighand->action[SIGCHLD - 1].sa.sa_handler = SIG_IGN;
	spin_unlock_irq(&me->sighand->siglock);
...
	rcu_read_lock();
	read_lock(&tasklist_lock);
	nr = 2;
	idr_for_each_entry_continue(&pid_ns->idr, pid, nr) {
		task = pid_task(pid, PIDTYPE_PID);
		if (task && !__fatal_signal_pending(task))
			group_send_sig_info(SIGKILL, SEND_SIG_PRIV, task, PIDTYPE_MAX);
	}
	read_unlock(&tasklist_lock);
	rcu_read_unlock();
```

1. `disable_pid_allocation()` снимает `PIDNS_ADDING`: с этого момента
   `fork()` внутри namespace (или `setns()` + `fork()` снаружи)
   получает `ENOMEM`. Без этого шага процессы могли бы рождаться
   быстрее, чем их убивают.
2. Обработчик `SIGCHLD` умирающего init заменяется на `SIG_IGN`: по
   правилам POSIX потомки процесса, игнорирующего `SIGCHLD`, не
   становятся зомби. Init не обязан собирать каждого.
3. Обход `idr` с номера 2 посылает `SIGKILL` каждому процессу
   namespace — сразу всей группе потоков. Обход `idr` намного дешевле,
   чем обход всего списка задач системы.
4. Дальше (за `...` в цитате) init ждёт в `kernel_wait4()`, пока не
   кончатся потомки, и затем в цикле, пока `pid_allocated` не опустится
   до одного-двух: в namespace могут оставаться зомби, чьи родители
   находятся снаружи (они вошли через `setns()`), и init должен
   дождаться их, чтобы сохранить инвариант «когда init собран,
   в namespace никого нет».

Отдельный случай — `reboot()` внутри PID namespace. Перезагрузить
машину из контейнера нельзя, и `reboot_pid_ns()` превращает вызов
в убийство init: `pid_ns->reboot` запоминает `SIGHUP` для перезагрузки
или `SIGINT` для выключения, init получает `SIGKILL`, а родитель
контейнера видит, что init «убит сигналом» `SIGHUP` или `SIGINT`,
и может решить, перезапускать ли контейнер.

## Mount namespace

### Копия дерева монтирования

Mount namespace — самый старый вид и, пожалуй, самый важный для
контейнеров: он определяет, какие файлы процесс вообще может найти.
В главе 14 мы видели, что дерево монтирования состоит из объектов
`struct mount`, связанных отношением «родитель — потомок», а каждый
`struct mount` принадлежит ровно одному `struct mnt_namespace`
(поле `mnt_ns`). Путь разрешается по дереву того namespace, в котором
находится процесс; точнее, разрешение начинается с корня
`current->fs->root` и переходит через точки монтирования, видимые в
этом дереве.

Новый mount namespace создаётся **копией** дерева родителя:

```c
// linux: fs/namespace.c
	old = ns->root;

	new_ns = alloc_mnt_ns(user_ns, false);
	if (IS_ERR(new_ns))
		return new_ns;

	guard(namespace_excl)();
	/* First pass: copy the tree topology */
	copy_flags = CL_COPY_UNBINDABLE | CL_EXPIRE;
	if (user_ns != ns->user_ns)
		copy_flags |= CL_SLAVE;
	new = copy_tree(old, old->mnt.mnt_root, copy_flags);
	if (IS_ERR(new)) {
		emptied_ns = new_ns;
		return ERR_CAST(new);
	}
	if (user_ns != ns->user_ns) {
		guard(mount_writer)();
		lock_mnt_tree(new);
	}
	new_ns->root = new;
```

- `copy_tree()` создаёт для каждого `struct mount` старого дерева
  новый `struct mount`, указывающий на **тот же** суперблок и тот же
  корневой dentry. Файловые системы не копируются и не монтируются
  заново: ext4 корня остаётся одним экземпляром с одним page cache.
  Копируется только «оглавление» — какие файловые системы где
  подключены.
- После копирования деревья независимы. `mount` и `umount` в одном из
  них не видны в другом, если не включён propagation (о нём ниже).
- Если новый namespace принадлежит **другому** user namespace, чем
  старый (то есть его создаёт процесс в новом user namespace), копия
  делается с флагом `CL_SLAVE` и «запирается» функцией
  `lock_mnt_tree()`. Это защита от непривилегированного пользователя,
  которую мы разберём ниже.

Вторая половина `copy_mnt_ns()` (её мы не цитируем) проходит по
старому и новому дереву параллельно, добавляет новые mount в новый
namespace и переводит `fs->root` и `fs->pwd` процесса на
соответствующие копии. Так процесс в новом namespace сохраняет корень
и текущий каталог, но они уже указывают в его собственное дерево.

### Propagation: shared, slave, private, unbindable

Полная независимость копий иногда мешает. Если администратор
подключает флешку в `/media`, хотелось бы, чтобы её увидели и службы
в отдельных mount namespace. Для этого в 2.6.15 появился **mount
propagation** — распространение событий монтирования между
точками монтирования разных namespace. У каждой точки монтирования есть
тип распространения:

| Тип | Поведение | В `mountinfo` |
|-----|-----------|---------------|
| shared | входит в peer group; mount/umount внутри неё распространяются всем членам группы и получаются от них | `shared:N` |
| slave | получает события от своей master-группы, но свои не отдаёт | `master:N` |
| private | не отдаёт и не получает | нет поля |
| unbindable | private, и вдобавок её нельзя сделать источником bind mount | `unbindable` |

Peer group — множество точек монтирования, которые «одно и то же место»
в разных деревьях. Когда `copy_tree()` копирует shared mount, копия
попадает в ту же peer group, что и оригинал. Systemd при загрузке
делает всё дерево shared (`mount --make-rshared /`), чтобы его службы
с `PrivateTmp=` и подобными получали монтирования хоста. Следствие:
новый mount namespace, созданный на такой машине, **связан** с
родителем, и монтирование внутри него распространится обратно на хост.
Поэтому первое, что делает контейнерный runtime и наша программа
`nsexec` с ключом `-P`, — `mount(NULL, "/", NULL, MS_REC | MS_PRIVATE,
NULL)`, то есть `mount --make-rprivate /`: разорвать все peer group
в своей копии. Только после этого можно безопасно монтировать.

На машине с systemd поле `shared:1` видно в `/proc/self/mountinfo`
у корня:

```text
$ grep ' / / ' /proc/self/mountinfo
29 1 259:2 / / rw,relatime shared:1 - ext4 /dev/nvme0n1p2 rw,errors=remount-ro
```

В нашем контейнере корень — overlayfs, собранный из слоёв образа,
и у него нет ни `shared:`, ни `master:`, то есть Docker сделал своё
дерево private:

```text
$ head -3 /proc/self/mountinfo | cut -c1-80
5923 5817 0:115 / / rw,relatime - overlay overlay rw,lowerdir=/var/lib/container
5925 5923 0:132 / /proc rw,nosuid,nodev,noexec,relatime - proc proc rw
5926 5923 0:133 / /dev rw,nosuid - tmpfs tmpfs rw,size=65536k,mode=755,inode64
```

Первые два числа — идентификатор этого mount и его родителя. Родитель
корня (5817) в нашем namespace не виден: это точка монтирования
в namespace хоста, к которой Docker прикрепил наш корень, и она
осталась «за» `pivot_root`.

Для непривилегированных user namespace ядро само делает копию slave
(`CL_SLAVE`): события хоста будут приходить в новый namespace, но
процесс, не имеющий прав на хосте, не сможет ничего распространить
обратно.

### Запертые точки монтирования

`lock_mnt_tree()` решает ещё одну проблему непривилегированных mount
namespace:

```c
// linux: fs/namespace.c
static void lock_mnt_tree(struct mount *mnt)
{
	struct mount *p;

	for (p = mnt; p; p = next_mnt(p, mnt)) {
		int flags = p->mnt.mnt_flags;
		/* Don't allow unprivileged users to change mount flags */
		flags |= MNT_LOCK_ATIME;

		if (flags & MNT_READONLY)
			flags |= MNT_LOCK_READONLY;

		if (flags & MNT_NODEV)
			flags |= MNT_LOCK_NODEV;

		if (flags & MNT_NOSUID)
			flags |= MNT_LOCK_NOSUID;

		if (flags & MNT_NOEXEC)
			flags |= MNT_LOCK_NOEXEC;
		/* Don't allow unprivileged users to reveal what is under a mount */
		if (list_empty(&p->mnt_expire) && p != mnt)
			flags |= MNT_LOCKED;
		p->mnt.mnt_flags = flags;
	}
}
```

Пользователь в своём user namespace имеет `CAP_SYS_ADMIN` над своим
mount namespace и может делать `mount` и `umount`. Но копия досталась
ему от хоста, где администратор принимал решения: смонтировал `/home`
только для чтения, `/tmp` — с `nosuid`, закрыл каталог с секретами,
смонтировав поверх него пустой tmpfs. Без защиты пользователь мог бы
перемонтировать `/home` на запись или отмонтировать tmpfs и увидеть,
что под ним.

- Флаги `MNT_LOCK_READONLY`, `MNT_LOCK_NODEV`, `MNT_LOCK_NOSUID`,
  `MNT_LOCK_NOEXEC`, `MNT_LOCK_ATIME` запрещают снимать
  соответствующие ограничения при `mount -o remount`.
- `MNT_LOCKED` у каждой точки монтирования, кроме корня копии,
  запрещает отмонтировать её по отдельности (`umount` вернёт `EINVAL`)
  и перемещать: то, что под ней, остаётся скрытым. Отмонтировать можно
  только целым поддеревом вместе с родителем.

Эти правила делают непривилегированный mount namespace безопасным:
пользователь может только **добавлять** монтирования поверх
унаследованных и только тех файловых систем, у которых есть флаг
`FS_USERNS_MOUNT`.

### `chroot` и `pivot_root`

Контейнеру нужен собственный корень — каталог с распакованным образом.
Сменить корень можно двумя способами, и они принципиально различаются.

`chroot()` меняет только `current->fs->root`, то есть точку, с которой
начинается разрешение абсолютных путей **для этого процесса**. Дерево
монтирования остаётся прежним, корень namespace — прежним, а старый
корень по-прежнему смонтирован и достижим: через открытый ранее file
descriptor, через `/proc/<pid>/root` другого процесса или через
повторный `chroot` с `CAP_SYS_CHROOT`. Поэтому `chroot` — не механизм
изоляции, и ядро даже запрещает процессу в `chroot` создавать user
namespace.

`pivot_root(new_root, put_old)` работает на уровне дерева
монтирования: делает точку монтирования `new_root` корнем mount
namespace, а прежний корень перевешивает в каталог `put_old` внутри
нового. После этого старый корень можно отмонтировать (`umount2(put_old,
MNT_DETACH)`), и в mount namespace не останется ни одной ссылки на
файловую систему хоста. Проверки в `path_pivot_root()` объясняют, что
требуется:

```c
// linux: fs/namespace.c
	ex_parent = new_mnt->mnt_parent;
	root_parent = root_mnt->mnt_parent;
	if (IS_MNT_SHARED(old_mnt) ||
		IS_MNT_SHARED(ex_parent) ||
		IS_MNT_SHARED(root_parent))
		return -EINVAL;
	if (new_mnt->mnt.mnt_flags & MNT_LOCKED)
		return -EINVAL;
	if (d_unlinked(new->dentry))
		return -ENOENT;
	if (new_mnt == root_mnt || old_mnt == root_mnt)
		return -EBUSY; /* loop, on the same file system  */
	if (!path_mounted(&root))
		return -EINVAL; /* not a mountpoint */
	if (!mnt_has_parent(root_mnt))
		return -EINVAL; /* absolute root */
	if (!path_mounted(new))
		return -EINVAL; /* not a mountpoint */
	if (!mnt_has_parent(new_mnt))
		return -EINVAL; /* absolute root */
	/* make sure we can reach put_old from new_root */
	if (!is_path_reachable(old_mnt, old_mp.mp->m_dentry, new))
		return -EINVAL;
	/* make certain new is below the root */
	if (!is_path_reachable(new_mnt, new->dentry, &root))
		return -EINVAL;
```

- Ни старый корень, ни новый, ни место для старого не должны быть
  shared: перестановка корней в одном namespace распространилась бы
  по peer group в другие, в том числе на хост. Отсюда ещё одна причина
  делать `--make-rprivate /` первым шагом.
- `new_root` должен быть **точкой монтирования**, а не просто
  каталогом. Если образ лежит в обычном каталоге, его делают точкой
  монтирования bind mount на самого себя: `mount --bind rootfs rootfs`.
- Текущий корень процесса тоже должен быть точкой монтирования и
  иметь родителя: в 7.0 истинный корень VFS — неизменяемая nullfs,
  поверх которой лежит rootfs (см. главу 2), поэтому `pivot_root()`
  работает и из initramfs.
- `put_old` должен находиться под `new_root`, а `new_root` — под
  текущим корнем.

После проверок функция отцепляет `new_mnt` от прежнего места и
прицепляет его на место корня, а прежний корень вешает на `put_old`;
затем `chroot_fs_refs()` переводит корень и текущий каталог всех
процессов, у которых они указывали на старый корень, на новый. Man-страница
`pivot_root(2)` описывает удобный приём: `pivot_root(".", ".")`,
выполненный в каталоге нового корня, кладёт старый корень **поверх**
нового в ту же точку, и следующий `umount2(".", MNT_DETACH)` убирает
его, не требуя отдельного каталога `put_old`. runc использует именно
его; в нашем контейнере мы для наглядности создадим каталог
`.oldroot`.

## UTS, IPC, network, cgroup и time

### UTS namespace

UTS namespace (от UNIX Time-sharing System: так называется структура,
которую возвращает `uname(2)`) — самый простой вид. Он хранит копию
`struct new_utsname`: имя системы, имя узла (hostname), версию ядра,
архитектуру и имя домена NIS.

```c
// linux: include/linux/uts_namespace.h
struct uts_namespace {
	struct new_utsname name;
	struct user_namespace *user_ns;
	struct ucounts *ucounts;
	struct ns_common ns;
} __randomize_layout;
```

При создании `clone_uts_ns()` просто копирует `name` из старого
namespace, так что новый начинает с прежним именем хоста. Меняет его
`sethostname()`:

```c
// linux: kernel/sys.c
SYSCALL_DEFINE2(sethostname, char __user *, name, int, len)
{
	int errno;
	char tmp[__NEW_UTS_LEN];

	if (!ns_capable(current->nsproxy->uts_ns->user_ns, CAP_SYS_ADMIN))
		return -EPERM;
...
		down_write(&uts_sem);
		u = utsname();
		memcpy(u->nodename, tmp, len);
		memset(u->nodename + len, 0, sizeof(u->nodename) - len);
```

Проверка — `CAP_SYS_ADMIN` относительно **владельца UTS namespace**,
а `utsname()` возвращает `&current->nsproxy->uts_ns->name`. Эти две
строки и есть весь механизм: имя берётся из namespace вызывающего
процесса, менять его может администратор именно этого namespace.
В нашем контейнере имя хоста — короткий идентификатор контейнера,
который Docker записал в новый UTS namespace:

```text
$ hostname
eae6e2ea1840
```

Имя домена NIS меняет `setdomainname()` с той же проверкой. Остальные
поля `uname()`, включая версию ядра, тоже лежат в namespace и
копируются, но изменить их нельзя: ядро одно.

### IPC namespace

IPC namespace изолирует объекты, у которых есть глобальные имена вне
файловой системы: очереди сообщений, семафоры и сегменты shared memory
System V (по ключам `key_t`) и очереди сообщений POSIX (по именам на
внутренней файловой системе mqueue). В главе 13 мы видели, что таблицы
этих объектов (`struct ipc_ids`) лежат в `struct ipc_namespace`, а
вместе с ними — и пределы `kernel.shmmax`, `kernel.msgmax` и
подобные. Процессы в разных IPC namespace с одним ключом получают
разные объекты. Две детали связаны с жизненным циклом. При входе в
другой IPC namespace (`unshare()` или `setns()`) ядро вызывает
`exit_sem()`: список отмен `SEM_UNDO` относится к семафорам старого
namespace, которые станут недоступны. По той же причине `clone()`
запрещает сочетание `CLONE_NEWIPC | CLONE_SYSVSEM`. А POSIX-очереди
видны через файловую систему mqueue, которая монтируется отдельно для
каждого IPC namespace: Docker монтирует её в `/dev/mqueue` контейнера.

### Network namespace

Network namespace — самый объёмный вид: в нём живёт вся сетевая
подсистема. `struct net` содержит списки сетевых устройств, таблицы
маршрутизации, правила netfilter и nftables, хеш-таблицы сокетов,
все sysctl из `/proc/sys/net`, счётчики `/proc/net/snmp` — всё, что
в главе 21 мы называли «сетевой стек». Каждое устройство
`net_device` принадлежит одному network namespace, каждый сокет
(`sk->sk_net`) — тоже, и пакет, пришедший на устройство, ищет сокет
только в namespace этого устройства.

Как создаётся столько состояния сразу? Каждая сетевая подсистема
регистрирует набор функций `struct pernet_operations`:

```c
// linux: include/net/net_namespace.h
struct pernet_operations {
	struct list_head list;
...
	int (*init)(struct net *net);
	void (*pre_exit)(struct net *net);
	void (*exit)(struct net *net);
	void (*exit_batch)(struct list_head *net_exit_list);
	/* Following method is called with RTNL held. */
	void (*exit_rtnl)(struct net *net,
			  struct list_head *dev_kill_list);
	unsigned int * const id;
	const size_t size;
};
```

`register_pernet_subsys()` и `register_pernet_device()` добавляют их
в глобальный список `pernet_list`, а при создании нового namespace
`setup_net()` вызывает `init` каждой подсистемы:

```c
// linux: net/core/net_namespace.c
	list_for_each_entry(ops, &pernet_list, list) {
		error = ops_init(ops, net);
		if (error < 0)
			goto out_undo;
	}
```

Поле `size` позволяет подсистеме попросить отдельную область памяти
на каждый namespace (её номер хранится в `*id`), а `ops_init()`
выделяет её перед вызовом `init`. Так IPv4 создаёт свои таблицы
маршрутов, netfilter — пустые таблицы правил, а драйвер loopback
(`loopback_net_ops` в `drivers/net/loopback.c`) — устройство `lo`.
Поэтому в новом network namespace всегда есть ровно одно устройство —
`lo`, причём в состоянии DOWN, и больше ничего: ни адресов, ни
маршрутов, ни правил. Уничтожение идёт в обратном порядке через `exit`,
причём пакетно: `exit_batch` позволяет подсистеме разобрать сразу
много namespace одним `synchronize_rcu()`.

Чтобы связать namespace с внешним миром, используют виртуальные
устройства, которые можно перемещать между namespace. Главное из них —
**veth**: пара устройств, соединённых «проводом», — кадр, отправленный
в одно, принимается другим. Один конец остаётся на хосте и
подключается к мосту (bridge) или маршрутизируется, другой переносится
в контейнер. Так устроена сеть нашего контейнера:

```text
$ ip -br link
lo               UNKNOWN        00:00:00:00:00:00 <LOOPBACK,UP,LOWER_UP>
eth0@if6         UP             da:98:50:93:16:20 <BROADCAST,MULTICAST,UP,LOWER_UP>
$ ip -br addr
lo               UNKNOWN        127.0.0.1/8 ::1/128
eth0@if6         UP             172.17.0.3/16
```

Запись `eth0@if6` означает: устройство `eth0`, у которого есть пара
(peer) с индексом интерфейса 6 — но в **другом** namespace, поэтому
`ip` не может показать её имя. На хосте это устройство вида
`vethXXXXXXX`, подключённое к мосту `docker0`. Перемещает устройство
в другой namespace `ip link set DEV netns PID` (через netlink, функция
`__dev_change_net_namespace()`), и для этого нужна `CAP_NET_ADMIN`
в обоих namespace.

Процессу не обязательно находиться в network namespace, чтобы
пользоваться им: сокет навсегда привязан к namespace, в котором он
создан. Процесс может сделать `setns()` в другой network namespace,
создать там сокет и вернуться обратно — сокет останется «там». На этом
основаны демоны, обслуживающие несколько namespace сразу.

### Cgroup namespace

Cgroup namespace виртуализирует **вид** иерархии cgroup: путь в
`/proc/self/cgroup` и корень файловой системы `cgroup2`, смонтированной
изнутри. Без него процесс в контейнере видел бы в `/proc/self/cgroup`
путь вроде `0::/system.slice/docker-eae6e2ea1840.scope` и узнал бы
о структуре хоста. Структура проста:

```c
// linux: include/linux/cgroup_namespace.h
struct cgroup_namespace {
	struct ns_common	ns;
	struct user_namespace	*user_ns;
	struct ucounts		*ucounts;
	struct css_set          *root_cset;
};
```

`root_cset` — набор cgroup (что такое `css_set`, разберём в разделе
о cgroups), который в этом namespace считается корнем. При создании
`copy_cgroup_ns()` берёт `css_set` текущего процесса, то есть
корнем становится cgroup, в которой процесс находится в момент
`unshare()`. При `clone3()` с `CLONE_INTO_CGROUP` процесс-потомок
окажется в другой cgroup, чем родитель, и ядро это учитывает
в `cgroup_post_fork()`:

```c
// linux: kernel/cgroup/cgroup.c
	/* Make the new cset the root_cset of the new cgroup namespace. */
	if (kargs->flags & CLONE_NEWCGROUP) {
		struct css_set *rcset = child->nsproxy->cgroup_ns->root_cset;

		get_css_set(cset);
		child->nsproxy->cgroup_ns->root_cset = cset;
		put_css_set(rcset);
	}
```

Корнем нового namespace становится `css_set` потомка, уже помещённого
в целевую cgroup. Внутри нашего контейнера это выглядит так:

```text
$ cat /proc/self/cgroup
0::/
```

Мы в «корне», хотя на хосте это глубоко вложенный каталог. Пути
процессов из других частей иерархии показываются относительно корня
namespace с `..`, а файловая система `cgroup2`, смонтированная
изнутри, показывает только поддерево. Cgroup namespace — это ещё и
граница делегирования: при опции монтирования `nsdelegate` (она есть
в нашем `/proc/self/mountinfo` у `/sys/fs/cgroup`) процесс не может
перемещать процессы через границу своего cgroup namespace. Подробнее —
в разделе о делегировании.

### Time namespace

Time namespace — самый молодой вид (5.6). Он появился ради миграции
контейнеров между машинами (CRIU): у процесса, перенесённого на другую
машину, `CLOCK_MONOTONIC` и `CLOCK_BOOTTIME` не должны прыгать назад
или вперёд, иначе сломаются таймеры (timer) и тайм-ауты. Namespace
хранит смещения этих двух часов (а заодно `CLOCK_MONOTONIC_RAW`,
`CLOCK_MONOTONIC_COARSE`, `CLOCK_BOOTTIME_ALARM`, которые от них
производны):

```c
// linux: include/linux/time_namespace.h
struct timens_offsets {
	struct timespec64 monotonic;
	struct timespec64 boottime;
};
```

`CLOCK_REALTIME` не виртуализируется: настенное время одно на всю
машину, и смещать его — значит ломать сравнение меток времени между
процессами. Смещения видны и задаются в `/proc/<pid>/timens_offsets`:

```text
$ cat /proc/self/timens_offsets
monotonic           0         0
boottime            0         0
```

Docker создал нам time namespace (мы видели это в `lsns`), но смещения
нулевые. Записать их можно только **до** того, как в namespace вошёл
первый процесс; проверка в `proc_timens_set_offset()`:

```c
// linux: kernel/time/namespace.c
	mutex_lock(&timens_offset_lock);
	if (time_ns->frozen_offsets) {
		err = -EACCES;
		goto out_unlock;
	}
```

`frozen_offsets` ставится, когда namespace впервые становится
активным для какой-то задачи. Отсюда тот же приём, что у PID
namespace: `unshare(CLONE_NEWTIME)` меняет только
`time_ns_for_children`; процесс записывает смещения в
`/proc/self/timens_offsets` (файл относится к namespace для потомков),
и затем `fork()` или `exec` переводит в namespace первую задачу.
Запись требует `CAP_SYS_TIME` относительно владельца namespace.

Как смещение доходит до `clock_gettime()`, которое выполняется в vDSO
без входа в ядро (главы 3 и 19)? Процессу в непервичном time namespace
ядро отображает вместо обычной страницы данных vDSO особую страницу,
в которой счётчик последовательности всегда нечётный, а
`clock_mode` равен `VDSO_CLOCKMODE_TIMENS`. Код vDSO, увидев это,
переходит на вторую страницу — с данными хоста — вычисляет время и
прибавляет смещение namespace. Отображение страниц делается при `exec`
и не меняется на ходу; поэтому сменить time namespace у процесса с уже
отображённым vDSO нельзя, и ядро делает это только для новых задач,
в `timens_on_fork()` и `exec_task_namespaces()`.

## cgroups v2: устройство

### Почему понадобилась вторая версия

В первой версии cgroups каждая иерархия была отдельной файловой
системой `cgroup`, к которой при монтировании привязывался произвольный
набор контроллеров. Обычно получалось по иерархии на контроллер:
`/sys/fs/cgroup/memory`, `/sys/fs/cgroup/cpu,cpuacct`,
`/sys/fs/cgroup/blkio`, `/sys/fs/cgroup/pids` — и процесс находился
в отдельном узле каждой из них. Гибкость обернулась тремя проблемами.

- **Контроллеры не могли сотрудничать.** Writeback грязных страниц
  (см. главу 11) — это одновременно память (memory) и ввод-вывод (io):
  чтобы притормозить запись группы, превысившей свою долю ввода-вывода,
  нужно знать, какая memory cgroup владеет страницей и какая io cgroup
  ей соответствует. При независимых иерархиях соответствия нет. Только
  в v2, где у процесса один узел для всех контроллеров, появился
  учёт writeback по cgroup.
- **Нет единой точки делегирования.** Чтобы отдать контейнеру
  поддерево, нужно было отдать по поддереву в каждой иерархии
  и следить, чтобы они согласованно менялись.
- **Процессы во внутренних узлах.** В v1 процессы могли находиться
  в узле одновременно с дочерними узлами, и каждый контроллер сам
  решал, как делить ресурс между «своими» процессами и группами-детьми;
  решения были разными и плохо определёнными.

Вторая версия, разработанная Tejun Heo и стабильная с Linux 4.5,
отвечает на всё сразу: **одна иерархия**, в которой процесс находится
ровно в одном узле; контроллеры включаются **по поддеревьям**;
процессы находятся только в **листьях** (если в узле включены
контроллеры для детей, своих процессов в нём быть не может). Код v1
в ядре 7.0 ещё есть (`kernel/cgroup/cgroup-v1.c`), но systemd
перестал его поддерживать, и в этой главе мы говорим только о v2.

### Файловая система `cgroup2`

Интерфейс cgroup v2 — псевдофайловая система `cgroup2`, построенная,
как sysfs, на kernfs (глава 15 и глава 20). Её монтирует systemd
при загрузке в `/sys/fs/cgroup`:

```text
$ grep cgroup2 /proc/self/mountinfo
5929 5928 0:30 / /sys/fs/cgroup ro,nosuid,nodev,noexec,relatime - cgroup2 cgroup rw,nsdelegate,memory_recursiveprot,memory_hugetlb_accounting
```

Это строка из нашего контейнера: Docker смонтировал `cgroup2` только
для чтения (`ro` в опциях точки монтирования), а опции суперблока —
общие для всей системы, потому что иерархия v2 одна. `nsdelegate`
делает cgroup namespace границей делегирования,
`memory_recursiveprot` распространяет защиту `memory.min`/`memory.low`
на поддерево, `memory_hugetlb_accounting` включает huge page из
hugetlbfs в учёт памяти. Каждый каталог — узел иерархии, и `mkdir`
в нём создаёт дочерний узел, а `rmdir` удаляет пустой. В каждом узле
есть файлы ядра `cgroup.*` и файлы включённых контроллеров:

```text
$ ls /sys/fs/cgroup | head -20
cgroup.controllers
cgroup.events
cgroup.freeze
cgroup.kill
cgroup.max.depth
cgroup.max.descendants
cgroup.pressure
cgroup.procs
cgroup.stat
cgroup.stat.local
cgroup.subtree_control
cgroup.threads
cgroup.type
cpu.idle
cpu.max
cpu.max.burst
cpu.pressure
cpu.stat
cpu.stat.local
cpu.uclamp.max
$ cat /sys/fs/cgroup/cgroup.controllers
cpuset cpu io memory hugetlb pids rdma misc dmem
```

Основные файлы ядра:

| Файл | Назначение |
|------|------------|
| `cgroup.procs` | PID процессов узла; запись PID перемещает процесс сюда |
| `cgroup.threads` | TID потоков; для threaded-поддеревьев |
| `cgroup.controllers` | контроллеры, доступные в узле (включены у родителя) |
| `cgroup.subtree_control` | контроллеры, включённые для детей узла |
| `cgroup.events` | `populated` (есть ли процессы в поддереве), `frozen` |
| `cgroup.type` | `domain`, `threaded`, `domain threaded`, `domain invalid` |
| `cgroup.max.depth`, `cgroup.max.descendants` | пределы роста поддерева |
| `cgroup.stat` | число потомков и «умирающих» потомков |
| `cgroup.freeze`, `cgroup.kill` | заморозить или убить всё поддерево |

Программа `cginfo` из примеров находит cgroup процесса и читает её
главные файлы. Сначала она берёт путь из `/proc/<pid>/cgroup` — для
v2 это строка вида `0::<путь>` (номер иерархии 0, пустой список
контроллеров), затем ищет в `/proc/self/mountinfo`, куда смонтирована
`cgroup2`:

```text
$ ./build/cginfo
cgroup (in our ns)       /
directory                /sys/fs/cgroup
cgroup.type              domain
cgroup.controllers       cpuset cpu io memory hugetlb pids rdma misc dmem
cgroup.subtree_control
cgroup.events            populated 1 frozen 0
cpu.weight               100
cpu.max                  max 100000
memory.current           3127853056
memory.high              max
memory.max               max
pids.current             28
pids.max                 16487
```

Хотя путь — `/`, это не корень иерархии хоста: в корне нет файлов
`cpu.weight` и `memory.max` (у них флаг `CFTYPE_NOT_ON_ROOT`, потому
что ограничивать всю систему бессмысленно). Мы видим их потому, что
корень нашего cgroup namespace — узел контейнера на хосте. Лимит
памяти Docker не ставил (`max`), а число задач ограничено значением
16487. В `memory.current` — 3 ГиБ: в эту цифру входит page cache
файлов, которые читали процессы контейнера, — сборки ядра, PDF этой
книги и так далее.

### Структуры ядра: `cgroup`, `css`, `css_set`

Каждому каталогу иерархии соответствует `struct cgroup`, а каждой паре
«узел, контроллер» — объект **состояния контроллера** (cgroup subsystem
state, `css`). Контроллер (в исходниках он называется subsystem)
описывается `struct cgroup_subsys` с набором методов: `css_alloc`
создаёт состояние для нового узла, `can_attach`/`attach` вызываются при
перемещении задач, `can_fork`/`fork` — при создании, `exit` — при
завершении. Состояние контроллера встраивает общую часть:

```c
// linux: include/linux/cgroup-defs.h
struct cgroup_subsys_state {
	/* PI: the cgroup that this css is attached to */
	struct cgroup *cgroup;

	/* PI: the cgroup subsystem that this css is attached to */
	struct cgroup_subsys *ss;

	/* reference count - access via css_[try]get() and css_put() */
	struct percpu_ref refcnt;
...
	/*
	 * siblings list anchored at the parent's ->children
	 *
	 * linkage is protected by cgroup_mutex or RCU
	 */
	struct list_head sibling;
	struct list_head children;
...
	/*
	 * PI: the parent css.	Placed here for cache proximity to following
	 * fields of the containing structure.
	 */
	struct cgroup_subsys_state *parent;
```

Конкретный контроллер встраивает `css` первым полем в свою структуру:
`struct mem_cgroup` начинается с `struct cgroup_subsys_state css`,
`struct task_group` планировщика — тоже. Поле `parent` образует
дерево состояний контроллера, которое повторяет дерево cgroup, но
только по узлам, где контроллер включён. Счётчик ссылок — per-CPU
(`percpu_ref`): его берут и отпускают на горячих путях (каждая
страница памяти, отнесённая к memory cgroup, держит ссылку на её
`css`), и атомарный счётчик в одной кэш-линии стал бы узким местом.

Как задача связана с cgroup? Напрямую — никак. В `task_struct` есть
поле `struct css_set __rcu *cgroups`:

```c
// linux: include/linux/cgroup-defs.h
/*
 * A css_set is a structure holding pointers to a set of
 * cgroup_subsys_state objects. This saves space in the task struct
 * object and speeds up fork()/exit(), since a single inc/dec and a
 * list_add()/del() can bump the reference count on the entire cgroup
 * set for a task.
 */
struct css_set {
	/*
	 * Set of subsystem states, one for each subsystem. This array is
	 * immutable after creation apart from the init_css_set during
	 * subsystem registration (at boot time).
	 */
	struct cgroup_subsys_state *subsys[CGROUP_SUBSYS_COUNT];

	/* reference count */
	refcount_t refcount;
...
	/* the default cgroup associated with this css_set */
	struct cgroup *dfl_cgrp;

	/* internal task count, protected by css_set_lock */
	int nr_tasks;

	/*
	 * Lists running through all tasks using this cgroup group.
	 * mg_tasks lists tasks which belong to this cset but are in the
	 * process of being migrated out or in.  Protected by
	 * css_set_lock, but, during migration, once tasks are moved to
	 * mg_tasks, it can be read safely while holding cgroup_mutex.
	 */
	struct list_head tasks;
	struct list_head mg_tasks;
	struct list_head dying_tasks;
```

`css_set` — тот же приём, что `nsproxy`: неизменяемый разделяемый набор
указателей, по одному на контроллер. Все задачи одной cgroup делят
один `css_set`, и `fork()` берёт на него одну ссылку. Контроллер,
которому нужно состояние задачи, читает
`task->cgroups->subsys[memory_cgrp_id]` (макрос `task_css()`) под RCU
— это один переход по указателю.

Важная тонкость: `subsys[i]` указывает не обязательно на `css` узла,
в котором находится задача. Если в узле контроллер не включён,
указатель ведёт на `css` ближайшего предка, где он включён. Задача
в `/a/b`, где у `/a` включён memory, а у `/a/b` нет, учитывается в
memory cgroup `/a`. `dfl_cgrp` хранит сам узел задачи. Перемещение
задачи — это поиск (или создание) `css_set` с нужным набором
указателей в хеш-таблице (`find_css_set()`) и подмена
`task->cgroups` под RCU; старый набор освобождается, когда последняя
задача его покидает.

Сами `struct cgroup` и `css_set` связаны отношением «многие ко многим»
через `struct cgrp_cset_link`: у cgroup есть список всех `css_set`,
указывающих на неё, а у `css_set` — список cgroup. Отсюда
`cgroup.procs`: чтобы перечислить процессы узла, ядро обходит его
`css_set` и списки `tasks` в каждом.

### Перемещение процессов и правила иерархии

Процесс перемещается записью его PID в `cgroup.procs` целевого узла.
Перемещается вся группа потоков сразу; поток по отдельности
перемещается через `cgroup.threads`, и только внутри threaded-поддерева.
Обработчик записи — `__cgroup_procs_write()`:

```c
// linux: kernel/cgroup/cgroup.c
	/* find the source cgroup */
	spin_lock_irq(&css_set_lock);
	src_cgrp = task_cgroup_from_root(task, &cgrp_dfl_root);
	spin_unlock_irq(&css_set_lock);

	/*
	 * Process and thread migrations follow same delegation rule. Check
	 * permissions using the credentials from file open to protect against
	 * inherited fd attacks.
	 */
	scoped_with_creds(of->file->f_cred)
		ret = cgroup_attach_permissions(src_cgrp, dst_cgrp,
						of->file->f_path.dentry->d_sb,
						threadgroup, ctx->ns);
	if (ret)
		goto out_finish;

	ret = cgroup_attach_task(dst_cgrp, task, threadgroup);
```

Права проверяются с учётными данными **открывшего** файл, как и
у `uid_map`: иначе непривилегированный процесс мог бы открыть
`cgroup.procs`, передать дескриптор setuid-программе и заставить её
записать нужный PID. `cgroup_attach_permissions()` проверяет три вещи.

Первая — право записи в `cgroup.procs` **общего предка** исходного
и целевого узлов:

```c
// linux: kernel/cgroup/cgroup.c
	/* find the common ancestor */
	while (!cgroup_is_descendant(dst_cgrp, com_cgrp))
		com_cgrp = cgroup_parent(com_cgrp);

	/* %current should be authorized to migrate to the common ancestor */
	ret = cgroup_may_write(com_cgrp, sb);
	if (ret)
		return ret;

	/*
	 * If namespaces are delegation boundaries, %current must be able
	 * to see both source and destination cgroups from its namespace.
	 */
	if ((cgrp_dfl_root.flags & CGRP_ROOT_NS_DELEGATE) &&
	    (!cgroup_is_descendant(src_cgrp, ns->root_cset->dfl_cgrp) ||
	     !cgroup_is_descendant(dst_cgrp, ns->root_cset->dfl_cgrp)))
		return -ENOENT;
```

Это правило — основа делегирования. Права на файл обычные, DAC
(`inode_permission()` на inode `cgroup.procs`). Если администратор
сделал пользователя владельцем каталога `/sys/fs/cgroup/user.slice/
user-1000.slice/user@1000.service` и его файла `cgroup.procs`, то
пользователь может переставлять процессы **внутри** этого поддерева:
общий предок любых двух его узлов лежит в поддереве и принадлежит ему.
Но вынести процесс наружу или внести чужой он не может: общий предок
оказался бы выше, в узле администратора. При `nsdelegate` к этому
добавляется граница cgroup namespace: оба узла должны быть видны из
namespace процесса.

Вторая — правило «нет внутренних процессов» в
`cgroup_migrate_vet_dst()`:

```c
// linux: kernel/cgroup/cgroup.c
	/* apply no-internal-process constraint */
	if (dst_cgrp->subtree_control)
		return -EBUSY;
```

Если в узле включены контроллеры для детей (`subtree_control` не
пуст), поместить в него процесс нельзя: `EBUSY`. Симметричная проверка
стоит в `cgroup_vet_subtree_control_enable()`: включить контроллеры
для детей в узле, где есть процессы, тоже нельзя. Корень — исключение:
в нём живут процессы, которые ещё никто не распределил, и потоки ядра.
Смысл правила — ресурс делится между узлами одного уровня, а не между
узлами и «случайными» процессами родителя. Если у родителя `cpu.weight`
100 и два ребёнка по 100, каждый получает половину; будь у родителя
ещё и свои процессы, было бы непонятно, как они конкурируют с детьми.
Поэтому systemd кладёт процессы в листья (`.scope` и `.service`),
а промежуточные узлы (`.slice`) пусты.

Третья — для перемещения отдельного потока: исходный и целевой узел
должны принадлежать одному domain-узлу (`dom_cgrp`), то есть поток
не может уйти из threaded-поддерева своего процесса. Threaded-режим
(`echo threaded > cgroup.type`) — исключение из правил v2 для
контроллеров, которые умеют работать с потоками (cpu, cpuset, pids,
perf_event): в таком поддереве потоки одного процесса могут находиться
в разных узлах, а правило внутренних процессов не действует. Memory и
io в threaded-поддеревьях не работают: память и ввод-вывод принадлежат
процессу целиком.

### Включение контроллеров: `subtree_control`

Контроллер работает в узле, только если включён у его родителя.
`cgroup.controllers` узла перечисляет доступные контроллеры (те, что
включены в `cgroup.subtree_control` родителя), а записью в
`cgroup.subtree_control` узел включает их для своих детей:

```text
# cd /sys/fs/cgroup
# cat cgroup.subtree_control
cpuset cpu io memory pids
# mkdir demo demo/a demo/b
# cat demo/cgroup.controllers
cpuset cpu io memory pids
# ls demo/a | grep -c '^memory'
0
# echo '+memory +pids' > demo/cgroup.subtree_control
# ls demo/a | grep '^memory' | head -4
memory.current
memory.events
memory.events.local
memory.high
# echo $$ > demo/cgroup.procs
-bash: echo: write error: Device or resource busy
```

1. В корне systemd уже включил пять контроллеров для детей, поэтому
   в `demo` они доступны.
2. В `demo/a` файлов `memory.*` нет: `demo` ещё не включил memory
   для своих детей.
3. После `+memory +pids` в `demo/cgroup.subtree_control` у `a` и `b`
   появились файлы контроллеров. В ядре в этот момент для каждого
   ребёнка вызывается `css_alloc` контроллера, и все `css_set`,
   указывающие на эти узлы, пересоздаются с новыми указателями.
4. Попытка поместить оболочку в `demo` даёт `EBUSY`: это внутренний
   узел с включёнными контроллерами. В `demo/a` или `demo/b` та же
   запись прошла бы.

Каждый контроллер, кроме того, может зависеть от другого (поле
`depends_on`): io требует memory для учёта writeback, и ядро включит
memory неявно, не показывая его в `cgroup.subtree_control`.

### Делегирование

Делегирование — передача поддерева под управление менее
привилегированному пользователю. Документация
(`Documentation/admin-guide/cgroup-v2.rst`, раздел «Delegation»)
описывает его через права на файлы: администратор меняет владельца
каталога поддерева и файлов `cgroup.procs`, `cgroup.threads`,
`cgroup.subtree_control` в нём. Остальные файлы узла (в том числе
`memory.max`) остаются за администратором: делегированный пользователь
не может поменять лимиты собственного корня, но может создавать узлы
внутри (`mkdir` по правам каталога) и ставить лимиты им — они всё равно
ограничены лимитом корня.

Так systemd устроил пользовательские сеансы: узел
`user@1000.service` принадлежит пользователю 1000, и его менеджер
`systemd --user` раскладывает пользовательские службы по своим
узлам. На том же механизме работают rootless-контейнеры Podman: им
нужна делегированная cgroup, иначе лимиты ресурсов не работают.

При опции `nsdelegate` cgroup namespace становятся границами
делегирования и без смены владельца. Процесс внутри cgroup namespace
не может писать в файлы корня своего namespace, кроме помеченных
`CFTYPE_NS_DELEGATABLE` (`cgroup.procs`, `cgroup.threads`,
`cgroup.subtree_control`): проверка стоит в `cgroup_file_write()`.
Иначе root контейнера, видящий свой узел как `/`, мог бы поднять себе
`memory.max`.

### `CLONE_INTO_CGROUP`, `cgroup.freeze` и `cgroup.kill`

Классический способ запустить процесс в cgroup — `fork()`, затем
записать PID потомка в `cgroup.procs`. Между этими шагами потомок
работает в cgroup родителя и успевает что-то потребить; кроме того,
перемещение процесса с уже выделенной памятью не переносит её учёт
(страницы остаются отнесёнными к старой memory cgroup). Linux 5.7
добавил флаг `clone3()` `CLONE_INTO_CGROUP`: в `struct clone_args`
передаётся file descriptor каталога целевой cgroup, и потомок
**рождается** в ней. Комментарий в `cgroup_css_set_fork()` прямо
говорит, что это эквивалент «открыть `cgroup.procs` и записать PID»,
выполненный атомарно с правами вызывающего; проверки те же —
`cgroup_may_write()` и `cgroup_attach_permissions()`. Этот флаг
использует systemd для запуска служб и наш контейнер в конце главы.

Два файла управляют всем поддеревом сразу. Запись `1` в
`cgroup.freeze` замораживает все задачи поддерева: они останавливаются
на границе возврата в user space, как при `SIGSTOP`, но без побочных
эффектов сигналов, которые видны родителю и трассировщику; когда все
остановлены, `cgroup.events` показывает `frozen 1`. Это нужно для
снимков и миграции контейнеров. Запись `1` в `cgroup.kill` посылает
`SIGKILL` всем процессам поддерева и не теряет тех, кто в этот момент
делает `fork()`: `cgroup_post_fork()` сравнивает номер поколения
`kill_seq` и убивает потомка, родившегося во время убийства. Без этого
«убить всё в контейнере» было бы гонкой с fork bomb.

Наконец, `cgroup.events` с полем `populated` и уведомлениями через
inotify или `poll()` сообщает менеджеру, что поддерево опустело: так
systemd узнаёт, что у службы не осталось процессов, даже если
главный процесс давно вышел, а его потомки сменили родителя.

## Контроллеры

### pids: число задач

Начнём с самого простого контроллера: он показывает, как контроллер
встраивается в ядро. Pids ограничивает число задач (процессов
и потоков) в поддереве — это защита от fork bomb, которую не даёт
`RLIMIT_NPROC`: тот считает задачи пользователя по всей системе,
а не группы. Счётчик ведётся в `fork()` через метод `can_fork`,
который `cgroup_can_fork()` вызывает из `copy_process()` до того, как
новая задача станет видимой:

```c
// linux: kernel/cgroup/pids.c
static int pids_try_charge(struct pids_cgroup *pids, int num, struct pids_cgroup **fail)
{
	struct pids_cgroup *p, *q;

	for (p = pids; parent_pids(p); p = parent_pids(p)) {
		int64_t new = atomic64_add_return(num, &p->counter);
		int64_t limit = atomic64_read(&p->limit);

		/*
		 * Since new is capped to the maximum number of pid_t, if
		 * p->limit is %PIDS_MAX then we know that this test will never
		 * fail.
		 */
		if (new > limit) {
			*fail = p;
			goto revert;
		}
		/*
		 * Not technically accurate if we go over limit somewhere up
		 * the hierarchy, but that's tolerable for the watermark.
		 */
		pids_update_watermark(p, new);
	}

	return 0;

revert:
	for (q = pids; q != p; q = parent_pids(q))
		pids_cancel(q, num);
	pids_cancel(p, num);

	return -EAGAIN;
}
```

В этой функции весь принцип иерархических лимитов cgroup.

1. Счётчик увеличивается не только в узле задачи, но и во **всех
   предках** до корня (корень не считается: `parent_pids(p)` для него
   `NULL`). Поэтому `pids.current` узла — это число задач во всём его
   поддереве, а лимит предка ограничивает сумму потомков.
2. Увеличение — атомарное «прибавить и прочитать» без блокировок;
   сравнение с лимитом идёт после. Если лимит превышен на каком-то
   уровне, ранее сделанные увеличения откатываются. Это оптимистичная
   схема: в редком случае гонки два `fork()` могут на мгновение увидеть
   завышенный счётчик и один из них получит отказ раньше времени, но
   превысить лимит нельзя.
3. Ошибка — `EAGAIN`, и `fork()` возвращает её процессу. Тот же код
   ошибки `fork()` возвращает при исчерпании `RLIMIT_NPROC`, так что
   программы обрабатывают её одинаково.
4. `pids_update_watermark()` обновляет `pids.peak` — максимум за время
   жизни узла.

При отказе `pids_event()` увеличивает счётчик `max` в `pids.events`
узла, **упёршегося** в лимит (а `pids.events.local` — в узле задачи),
и пишет в журнал ядра однократное сообщение `cgroup: fork rejected by
pids controller in <путь>`. В нашем контейнере:

```text
$ cat /sys/fs/cgroup/pids.max /sys/fs/cgroup/pids.current /sys/fs/cgroup/pids.peak
16487
28
51
$ cat /sys/fs/cgroup/pids.events
max 0
```

### memory: счётчик страниц и иерархия

Memory cgroup (memcg) — самый сложный контроллер: он вмешивается в
каждое выделение памяти для процесса. Что учитывается? Анонимная
память (куча, стек, `mmap` без файла), page cache файлов, которые
процессы группы читали и писали, shared memory и tmpfs, память ядра,
выделенная от имени группы с флагом `__GFP_ACCOUNT` (объекты slab для
inode, dentry, сокетных буферов, page tables, стеки ядра — см. главу 10),
и swap, если он используется. Разбивку показывает `memory.stat`:

```text
$ head -20 /sys/fs/cgroup/memory.stat
anon 159928320
file 2390499328
kernel 582680576
kernel_stack 458752
pagetables 2125824
sec_pagetables 0
percpu 4000
sock 0
vmalloc 16384
shmem 0
zswap 0
zswapped 0
file_mapped 128659456
file_dirty 40960
file_writeback 0
swapcached 7401472
anon_thp 0
file_thp 37748736
shmem_thp 0
inactive_anon 18825216
```

Из трёх гигабайт `memory.current` нашего контейнера анонимной памяти
всего 160 МиБ; 2,4 ГиБ — page cache (`file`), ещё 580 МиБ — память
ядра, в основном reclaimable slab (кэши inode и dentry от обхода
исходников ядра). Это обычная картина: page cache — самая большая и
самая легко освобождаемая часть учтённой памяти, и при приближении к
лимиту reclaim (глава 11) в первую очередь отбирает его.

Каждая страница, отнесённая к memcg, помнит её: в `struct folio`
есть поле `memcg_data` с указателем на `struct mem_cgroup` (для
страниц памяти ядра, выделенных с `__GFP_ACCOUNT`, — на промежуточный
`struct obj_cgroup`, флаг `MEMCG_DATA_KMEM`). Объекты slab мельче
страницы, и в одной slab-странице лежат объекты разных групп, поэтому
у slab вместо одного указателя — вектор `obj_cgroup`, по элементу на
объект. Страница остаётся отнесённой к группе,
в которой её впервые выделили, даже если процесс перешёл в другую
группу: в v2 учёт при перемещении не переносится. Page cache, который
прочитал один контейнер, учтён у него, даже если потом его читает
другой.

Счёт ведётся структурами `struct page_counter`: в v2 их у группы две,
`memory` и `swap` (в v1 вместо `swap` — `memsw`, память вместе со swap,
и ещё отдельные `kmem` и `tcpmem`). Попытка «зарядить» страницы:

```c
// linux: mm/page_counter.c
	for (c = counter; c; c = c->parent) {
		long new;
...
		new = atomic_long_add_return(nr_pages, &c->usage);
		if (new > c->max) {
			atomic_long_sub(nr_pages, &c->usage);
...
			if (track_failcnt)
				data_race(c->failcnt++);
			*fail = c;
			goto failed;
		}
		if (protection)
			propagate_protected_usage(c, new);
```

Это та же схема, что у pids: подъём по всем предкам с атомарным
прибавлением и откатом. `c->max` — значение `memory.max`. Функция
возвращает, на каком уровне случился отказ, и дальше reclaim
работает именно с той группой, которая упёрлась в лимит: если
контейнер ограничен 1 ГиБ, а внутри у него узел без лимита, память
будет освобождаться по всему поддереву контейнера.

Атомарная операция на каждую страницу на каждом уровне иерархии была
бы слишком дорогой. Поэтому memcg заряжает страницы пачками по
`MEMCG_CHARGE_BATCH` (64 страницы) и держит излишек в per-CPU запасе
(`consume_stock()` и `refill_stock()`): большинство выделений
обслуживаются из запаса без обращения к счётчикам. Цена — неточность:
`memory.current` может превышать реальное потребление на 64 страницы
на каждый CPU.

### memory: путь заряда и OOM

Главная функция — `try_charge_memcg()`; её вызывает обработчик page
fault для анонимной страницы, код page cache при добавлении страницы,
аллокатор slab для учитываемых объектов. Сокращённо:

```c
// linux: mm/memcontrol.c
retry:
	if (consume_stock(memcg, nr_pages))
		return ret;
...
	if (!do_memsw_account() ||
	    page_counter_try_charge(&memcg->memsw, batch, &counter)) {
		if (page_counter_try_charge(&memcg->memory, batch, &counter))
			goto done_restock;
...
	__memcg_memory_event(mem_over_limit, MEMCG_MAX, allow_spinning);
	raised_max_event = true;

	psi_memstall_enter(&pflags);
	nr_reclaimed = try_to_free_mem_cgroup_pages(mem_over_limit, nr_pages,
						    gfp_mask, reclaim_options, NULL);
	psi_memstall_leave(&pflags);

	if (mem_cgroup_margin(mem_over_limit) >= nr_pages)
		goto retry;
...
	if (nr_retries--)
		goto retry;
...
	if (mem_cgroup_oom(mem_over_limit, gfp_mask,
			   get_order(nr_pages * PAGE_SIZE))) {
		passed_oom = true;
		nr_retries = MAX_RECLAIM_RETRIES;
		goto retry;
	}
```

1. Сначала — per-CPU запас. Если в нём хватает страниц, заряд
   бесплатен.
2. Иначе `page_counter_try_charge()` для `memory` (и для `memsw` в v1,
   где swap учитывается вместе с памятью; в v2 swap — отдельный счётчик
   `memory.swap.max`). Успех — переход к `done_restock`, где излишек
   пачки кладётся в запас.
3. Лимит превышен: счётчик `max` в `memory.events` увеличивается,
   и запускается **reclaim внутри группы**:
   `try_to_free_mem_cgroup_pages()` проходит по LRU-спискам (глава 11)
   только этой memcg и её потомков, вытесняя page cache и отправляя
   анонимные страницы в swap. Время, проведённое в этом reclaim,
   учитывается PSI как задержка из-за памяти (`psi_memstall_enter()`).
4. Если reclaim освободил достаточно — повтор. Если нет — ещё несколько
   попыток (`MAX_RECLAIM_RETRIES`, 16).
5. Когда и это не помогло, `mem_cgroup_oom()` вызывает OOM killer
   **в пределах группы**: жертва выбирается только среди процессов
   этой memcg и её потомков (`out_of_memory()` с заполненным
   `oc->memcg`, см. главу 11), остальная система не затрагивается.
   Если в узле стоит `memory.oom.group` = 1, убивается вся группа
   целиком: для приложения из нескольких процессов это лучше, чем
   остаться без одного из них.

Счётчики этих событий видны в `memory.events`:

```text
$ cat /sys/fs/cgroup/memory.events
low 0
high 0
max 0
oom 0
oom_kill 0
oom_group_kill 0
sock_throttled 13
```

`max` — сколько раз заряд упирался в `memory.max`, `oom` — сколько раз
дошло до OOM, `oom_kill` — сколько процессов убито. `sock_throttled` —
сколько раз сетевой стек притормаживал сокеты группы из-за нехватки
памяти: сокетные буферы TCP тоже учитываются в memcg.

### memory: `memory.high` и защита

Жёсткий лимит `memory.max` срабатывает внезапно: пока память есть,
процесс работает на полной скорости, а на границе — reclaim и OOM.
Для мягкого управления в v2 есть `memory.high`. Превышение `high` не
вызывает отказа: заряд проходит, но в `done_restock` ядро записывает
число лишних страниц в `current->memcg_nr_pages_over_high` и вызывает
`set_notify_resume()`. При возврате в user space
(`resume_user_mode_work()`, та же точка, о которой шла речь в главе 3)
`mem_cgroup_handle_over_high()` сначала делает reclaim в группе, а если
группа всё ещё выше `high`, **усыпляет** процесс на время, растущее
квадратично с превышением, но не больше `MEMCG_MAX_HIGH_DELAY_JIFFIES`
(2 секунды) за раз. Процесс, который распух выше `high`, не убивается,
а замедляется, давая время reclaim и управляющим программам (например,
`systemd-oomd`) принять решение. Рекомендуемая схема: `high` немного
ниже `max`.

С другой стороны находятся гарантии. `memory.min` — память, которую
reclaim не отнимет у группы ни при каких условиях (если её не хватает,
система скорее вызовет глобальный OOM). `memory.low` — память, которую
reclaim отнимет, только если у всех незащищённых групп отнимать уже
нечего (событие `low` в `memory.events`). Защита иерархична: группа
не может защитить больше, чем защищено у родителя, а защищённая часть
родителя делится между детьми пропорционально их использованию. Опция
`memory_recursiveprot` распространяет защиту родителя на потомков,
у которых своя не задана; systemd монтирует `cgroup2` с ней.

Ещё два файла завершают картину. `memory.reclaim` позволяет
запустить reclaim вручную: запись `echo 100M > memory.reclaim` просит
ядро освободить 100 МиБ в группе — так работают проактивные
вытеснители, которые держат контейнеры «поджатыми». `memory.peak`
показывает максимум `memory.current` и с недавних версий сбрасывается
записью в файл (у каждого открывшего свой отсчёт).

### cpu: веса

Контроллер cpu встраивается в планировщик через групповое
планирование (CONFIG_FAIR_GROUP_SCHED), которое мы видели в главе 7:
каждой cgroup соответствует `struct task_group`, у которой на каждом
CPU есть собственная очередь `cfs_rq` и представляющая её
`sched_entity` в очереди родителя. Планировщик выбирает сначала
группу, потом задачу внутри группы. Распределение времени между
группами одного уровня задаётся весом.

```c
// linux: kernel/sched/sched.h
/*
 * cgroup weight knobs should use the common MIN, DFL and MAX values which are
 * 1, 100 and 10000 respectively. While it loses a bit of range on both ends, it
 * maps pretty well onto the shares value used by scheduler and the round-trip
 * conversions preserve the original value over the entire range.
 */
static inline unsigned long sched_weight_from_cgroup(unsigned long cgrp_weight)
{
	return DIV_ROUND_CLOSEST_ULL(cgrp_weight * 1024, CGROUP_WEIGHT_DFL);
}
```

`cpu.weight` принимает значения от 1 до 10000 со значением по
умолчанию 100, а планировщик внутри работает с весами в масштабе 1024
(вес задачи с nice 0). Формула переводит 100 в 1024, 200 в 2048 и так
далее, и `cpu_weight_write_u64()` передаёт результат в
`sched_group_set_shares()`. Есть и `cpu.weight.nice` — тот же вес,
выраженный значением nice от −20 до 19, для тех, кому привычнее эта
шкала.

Вес — **пропорциональная** доля, и она работает только при конкуренции.
Две группы с весами 100 и 300 на загруженной машине получат 25% и 75%
процессорного времени; если вторая группа простаивает, первая получит
всё. Деление иерархично: доля группы делится между её детьми по их
весам, и процессы внутри группы конкурируют только между собой. Отсюда
главный эффект для систем с systemd: пользователь, запустивший
`make -j64`, получает долю своего `user-1000.slice`, а не 64 доли
против одной у системных служб.

### cpu: квота `cpu.max`

Жёсткое ограничение — `cpu.max` в формате `квота период`
в микросекундах: `20000 100000` означает «не больше 20 мс на каждые
100 мс», то есть 20% одного CPU; `200000 100000` — два полных CPU.
По умолчанию `max 100000` — без ограничения. Механизм называется CFS
bandwidth control. У `task_group` есть общий для всех CPU пул времени
`cfs_bandwidth`, который раз в период пополняется на `quota`
таймером (hrtimer, глава 19). Очереди `cfs_rq` группы на каждом CPU
берут из пула кусками и расходуют их по мере работы задач:

```c
// linux: kernel/sched/fair.c
static void __account_cfs_rq_runtime(struct cfs_rq *cfs_rq, u64 delta_exec)
{
	/* dock delta_exec before expiring quota (as it could span periods) */
	cfs_rq->runtime_remaining -= delta_exec;

	if (likely(cfs_rq->runtime_remaining > 0))
		return;

	if (cfs_rq->throttled)
		return;
	/*
	 * if we're unable to extend our runtime we resched so that the active
	 * hierarchy can be throttled
	 */
	if (!assign_cfs_rq_runtime(cfs_rq) && likely(cfs_rq->curr))
		resched_curr(rq_of(cfs_rq));
}
```

1. При каждом обновлении статистики текущей задачи (из тика
   планировщика и при переключениях) из локального остатка
   `runtime_remaining` вычитается время, которое она проработала.
2. Пока остаток положительный, ничего не происходит: это быстрый
   путь без общих блокировок.
3. Остаток кончился — `assign_cfs_rq_runtime()` под спинлоком пула
   пытается взять из глобального пула следующий кусок, по умолчанию
   5 мс (sysctl `kernel.sched_cfs_bandwidth_slice_us`). Кусок нужен,
   чтобы не ходить в общий пул на каждом тике.
4. Если пул пуст, текущей задаче выставляется флаг перепланирования,
   и группа на этом CPU будет **throttled** до следующего пополнения.

В прежних ядрах throttling снимал с очереди сразу всю `cfs_rq` группы.
Это создавало проблему: задача, которая в этот момент выполнялась
в ядре и держала блокировку (например, `mmap_lock` или мьютекс файловой
системы), останавливалась вместе со всеми и задерживала задачи **других**
групп, ждущие этой блокировки, — инверсия приоритетов длиной в период.
В 7.0 throttling устроен по задачам: при выборе задачи из
ограниченной группы `pick_task_fair()` вызывает
`task_throttle_setup_work()`, которая через `task_work_add()` вешает
на задачу работу, выполняемую при возврате в user space. Задача
доделывает работу в ядре, отпускает блокировки и только на границе
возврата снимается с очереди функцией `throttle_cfs_rq_work()` и
помещается в список `throttled_limbo_list`, откуда её вернёт таймер
пополнения.

Результат виден в `cpu.stat`: `nr_periods` — сколько периодов прошло
с ограничением, `nr_throttled` — в скольких из них группа упиралась
в квоту, `throttled_usec` — сколько всего времени она провела в
ожидании. В нашем контейнере квоты нет, и эти поля нулевые:

```text
$ cat /sys/fs/cgroup/cpu.stat
usage_usec 68006759487
user_usec 66762383663
system_usec 1244375823
nice_usec 746644000
core_sched.force_idle_usec 0
nr_periods 0
nr_throttled 0
throttled_usec 0
nr_bursts 0
burst_usec 0
```

`cpu.max.burst` разрешает группе накапливать неиспользованную квоту
прошлых периодов (до указанного значения) и тратить её одним
всплеском — для сервисов с короткими пиками нагрузки, которым жёсткая
квота добавляет задержки (`nr_bursts`, `burst_usec`). `cpu.idle` = 1
переводит группу в класс `SCHED_IDLE`-подобных: она получает время
только когда остальным оно не нужно.

### io: пропускная способность и веса

Контроллер io действует на блочном уровне (глава 17) и предлагает три
модели.

- **`io.max`** — жёсткие лимиты на устройство: `8:0 rbps=10485760
  wiops=100` ограничивает чтение 10 МиБ/с и запись 100 операциями в
  секунду на диске 8:0. Реализует их blk-throttle: функция
  `blk_throtl_bio()`, которую мы видели в главе 17 на пути `bio`,
  задерживает запросы группы, превысившей лимит, во внутренней очереди.
- **`io.weight`** — пропорциональные доли, как у `cpu.weight`, от 1 до
  10000. Этот файл обслуживает контроллер iocost
  (`block/blk-iocost.c`), включаемый для устройства в корневом
  `io.cost.qos`: он оценивает «стоимость» каждого запроса по модели
  устройства (`io.cost.model`) и работает с любым планировщиком.
  У планировщика BFQ (глава 17) свой файл весов, `io.bfq.weight`
  со шкалой от 1 до 1000; он действует, только когда на устройстве
  выбран BFQ.
- **`io.latency`** — цель по задержке: если группа с этой настройкой
  не укладывается в целевую задержку, ядро притормаживает её
  менее защищённых соседей.

Важно, что ввод-вывод в v2 учитывается правильно и для отложенной
записи: страница page cache помнит memcg, memcg связана с io cgroup
того же узла, и writeback, выполняемый потоками ядра, относит `bio`
к группе-владельцу страницы. Это та кооперация контроллеров, ради
которой иерархию сделали единой. Статистика — в `io.stat`, построчно
по устройствам:

```text
$ cat /sys/fs/cgroup/io.stat
259:0 rbytes=38937239552 wbytes=34974240768 rios=3821771 wios=1101910 dbytes=0 dios=0
```

### Остальные контроллеры

Кратко об остальных, перечисленных в нашем `cgroup.controllers`.

- **cpuset** закрепляет группу за подмножеством CPU и NUMA-узлов
  памяти (`cpuset.cpus`, `cpuset.mems`); `cpuset.cpus.effective`
  показывает, что реально досталось с учётом родителя. Разделы
  (`cpuset.cpus.partition`) дробят планировщик на независимые домены
  балансировки (глава 7).
- **hugetlb** ограничивает huge page из hugetlbfs по размерам
  (`hugetlb.2MB.max`, `hugetlb.1GB.max`).
- **rdma** — ресурсы адаптеров RDMA, **misc** — скалярные ресурсы
  вроде ключей шифрования памяти виртуальных машин (SEV), **dmem** —
  новый контроллер памяти устройств (видеопамяти GPU).
- **perf_event** — позволяет `perf` считать события по cgroup; он
  включён всегда и в `cgroup.controllers` не показывается.
- **Устройства.** Контроллера devices в v2 нет: доступ к файлам
  устройств ограничивает программа eBPF типа `BPF_PROG_TYPE_CGROUP_DEVICE`,
  привязанная к cgroup (проверку `devcgroup_inode_permission()` мы
  видели в главе 22). Так делают runc и systemd (`DeviceAllow=`).
- **Freezer** в v2 стал частью ядра cgroup — это файл `cgroup.freeze`.

### PSI: давление ресурсов

Лимиты говорят, сколько группа **может** потребить; PSI (pressure stall
information) говорит, насколько она **страдает** от нехватки. В каждом
узле есть файлы `cpu.pressure`, `memory.pressure`, `io.pressure`:

```text
$ cat /sys/fs/cgroup/cpu.pressure /sys/fs/cgroup/memory.pressure
some avg10=95.34 avg60=90.71 avg300=73.93 total=39966517644
full avg10=0.00 avg60=0.00 avg300=0.00 total=2926713904
some avg10=0.00 avg60=0.00 avg300=0.00 total=18515798
full avg10=0.00 avg60=0.00 avg300=0.00 total=15970412
```

Строка `some` — доля времени, когда хотя бы одна задача группы была
готова работать, но ждала ресурса; `full` — когда ждали **все**
незанятые задачи и группа не продвигалась вовсе. `avg10`, `avg60`,
`avg300` — скользящие средние в процентах за 10, 60 и 300 секунд,
`total` — суммарное время в микросекундах. Наш контейнер в момент
измерения испытывал сильное давление на CPU: 95% времени за последние
10 секунд какая-то задача ждала процессора, — шесть CPU делили сборки
и тесты нескольких сессий, — а давления на память не было. Время
ожидания отмечают сами механизмы: `psi_memstall_enter()` в reclaim мы
видели в `try_charge_memcg()`. На PSI построены `systemd-oomd` и
`oomd` из Meta: они убивают группу, давление памяти которой держится
выше порога, раньше, чем дело дойдёт до OOM killer ядра.

## Контейнер своими руками

### Что делает runtime

Теперь у нас есть все детали, и мы можем повторить то, что делает
`runc`, получив от Docker или containerd каталог с образом и файл
`config.json`. Упрощённо его последовательность такая.

1. Подготовить корневую файловую систему: смонтировать слои образа
   через overlayfs (нижние слои только для чтения, верхний —
   для изменений контейнера).
2. Создать cgroup контейнера и записать в неё лимиты.
3. Создать процесс в новых namespace (и, если настроено, в новом user
   namespace с отображениями uid).
4. В новом процессе: сделать дерево монтирования приватным, смонтировать
   `/proc`, `/sys`, `/dev`, `/dev/pts`, `/dev/shm`, `/dev/mqueue`,
   bind mount томов; закрыть опасные файлы (`/proc/kcore`,
   `/proc/sys`, `/sys/firmware` — пустыми или только для чтения);
   выполнить `pivot_root()` и отмонтировать старый корень.
5. Задать имя хоста, rlimits, `oom_score_adj`.
6. Сбросить capability до разрешённого набора, применить профиль
   AppArmor или метку SELinux, при необходимости поставить
   `no_new_privs`, загрузить seccomp-фильтр — **последним**, потому
   что фильтр запретил бы многие вызовы, нужные для настройки.
7. Выполнить `execve()` программы контейнера.

Сеть настраивает не runc, а вызывающий: Docker создаёт пару veth,
переносит один конец в network namespace контейнера, назначает адрес
и маршрут. Наша программа `minicontainer` из примеров делает шаги 2–7
в минимальном виде; корень мы возьмём из каталога, который собирает
скрипт `mkrootfs.sh`: он копирует несколько программ хоста (`sh`, `ls`,
`ps`, `mount`, `ip` и другие) вместе с библиотеками, которые показывает
для них `ldd`.

### Шаг 1: cgroup до процесса

Родитель начинает с cgroup:

```c
{{#include ../../examples/23-namespaces-cgroups/minicontainer.c:cgroup}}
```

Каталог создаётся прямо под `/sys/fs/cgroup`, где systemd уже включил
контроллеры для детей, поэтому в нём сразу есть `memory.max`,
`pids.max` и `cpu.max` (на машине, где systemd управляет иерархией,
правильнее было бы попросить у него делегированный узел через
`systemd-run --scope -p Delegate=yes`, но для учебного примера
достаточно и так). `memory.swap.max` = 0 запрещает группе swap:
иначе при достижении `memory.max` анонимная память уходила бы
в swap, и OOM наступал бы гораздо позже. Лимит процессора
записывается как квота за период 100 мс. В конце каталог
открывается с `O_PATH`: этот дескриптор не даёт читать каталог, но
годится как ссылка на cgroup для `clone3()`.

### Шаг 2: процесс в новых namespace

```c
{{#include ../../examples/23-namespaces-cgroups/minicontainer.c:child}}
```

`clone3()` не имеет обёртки в glibc, поэтому вызывается через
`syscall()`. Без `CLONE_VM` он ведёт себя как `fork()`: потомок
получает копию адресного пространства и возвращается из того же вызова
с нулём, так что отдельный стек не нужен. Флаги: новые mount, PID,
UTS, IPC, cgroup и (по ключу `-n`) network namespace; user namespace
не создаётся, контейнер работает от настоящего root, как Docker по
умолчанию. `CLONE_INTO_CGROUP` с дескриптором из шага 1 помещает
потомка в подготовленную cgroup в момент рождения, и, как мы видели
в `cgroup_post_fork()`, эта же cgroup становится корнем его нового
cgroup namespace.

Второй аргумент `clone3()` — размер структуры, и это механизм
расширяемости вызова: поля в `struct clone_args` только добавляются
в конец, а ядро по размеру понимает, какую версию структуры ему
передали. Поле `cgroup` появилось в третьей версии, поэтому
`copy_clone_args_from_user()` в `kernel/fork.c` отвергает
`CLONE_INTO_CGROUP` с `EINVAL`, если размер меньше
`CLONE_ARGS_SIZE_VER2` (88 байт). Мы передаём `sizeof(args)` из
заголовка `<linux/sched.h>`, и с любым заголовком, где поле `cgroup`
уже есть, проверка проходит. Дескриптор может быть открыт с `O_PATH`:
`cgroup_css_set_fork()` берёт его через `fd_raw`, и комментарий там
прямо это разрешает; нельзя только передать дескриптор самого файла
`cgroup.procs`.

Потомок — первый процесс нового PID namespace, то есть его init.
Дальнейшая настройка выполняется уже внутри: имя хоста меняется
в новом UTS namespace и хоста не касается.

### Шаг 3: файловая система

```c
{{#include ../../examples/23-namespaces-cgroups/minicontainer.c:rootfs}}
```

Порядок здесь не случаен, и каждый шаг опирается на разобранное выше.

1. `MS_REC | MS_PRIVATE` на `/` разрывает peer group, которые
   `copy_tree()` унаследовал от хоста. Без этого все последующие
   монтирования распространились бы на хост, а `pivot_root()` вернул
   бы `EINVAL` на shared mount.
2. Bind mount каталога образа на самого себя делает его точкой
   монтирования — требование `pivot_root()`.
3. Новый `/proc` монтируется уже из нового PID namespace, поэтому
   показывает только процессы контейнера. `/sys` — только для чтения:
   sysfs показывает сетевые устройства network namespace того, кто её
   смонтировал, но через неё доступны и настройки всего ядра. `cgroup2`,
   смонтированная из нового cgroup namespace, показывает поддерево
   контейнера как корень. Для `/dev` — маленький tmpfs, в который
   bind mount переносит три безопасных устройства хоста. Не
   `devtmpfs`: тот показал бы все устройства хоста, включая диски.
4. `pivot_root(".", ".oldroot")` делает образ корнем mount namespace,
   прежний корень повисает в `/.oldroot`, и `umount2(MNT_DETACH)`
   отцепляет его целиком: дальше из контейнера нет ни одного пути
   к файлам хоста.

### Шаг 4: права и seccomp

```c
{{#include ../../examples/23-namespaces-cgroups/minicontainer.c:caps}}
```

Процесс работает от uid 0 с полным набором capability, и любая из них
действует на ресурсы хоста: namespace контейнера принадлежат
начальному user namespace. Поэтому capability нужно сузить. Мы удаляем
из bounding-набора всё, кроме 14 capability, которые Docker оставляет
по умолчанию (в главе 22 мы видели этот же набор в нашем контейнере).
Сами permitted и effective пока не трогаем: они ещё нужны, чтобы
загрузить seccomp-фильтр. Их урежет `execve()`. Для uid 0 ядро
считает файловые наборы fI и fP полными, и формула пересчёта из
главы 22 превращается в `pP' = pI | bounding` (плюс ambient-набор).
Поэтому вторая половина функции через `capget()`/`capset()` обнуляет
inheritable-набор, а `PR_CAP_AMBIENT_CLEAR_ALL` — ambient: обычно они
и так пусты, но если бы runtime унаследовал в них что-то лишнее, эти
capability пережили бы `execve()` в обход bounding-набора. После
этого `pP' = bounding`, и программа контейнера стартует ровно
с 14 capability. Пропали `CAP_SYS_ADMIN` (нельзя `mount`,
`pivot_root`, `sethostname`, создавать namespace), `CAP_SYS_MODULE`,
`CAP_SYS_TIME`, `CAP_NET_ADMIN` (нельзя настраивать сеть даже в своём
namespace) и `CAP_SYS_PTRACE`.

```c
{{#include ../../examples/23-namespaces-cgroups/minicontainer.c:seccomp}}
```

Фильтр устроен так же, как в главе 22: проверка архитектуры
(`AUDIT_ARCH_X86_64`; процесс, вызвавший ядро через 32-битный ABI,
убивается, потому что номера вызовов там другие и наш список к ним
неприменим), отказ вызовам x32 (у них установлен бит 30 номера)
и короткий список запрещённых вызовов, которые получают `EPERM`. Это
те вызовы, у которых большая поверхность атаки и которые обычной
программе в контейнере не нужны: `unshare()` и `setns()`,
загрузка модулей и нового ядра, eBPF, `perf_event_open()`,
`open_by_handle_at()` (с ним процесс с `CAP_DAC_READ_SEARCH` мог
открыть файл хоста по file handle в обход дерева монтирования —
известная атака «shocker» на ранний Docker) и ключи ядра, которые не
изолированы namespace.

Отдельно разобран `clone()`. Запретить его целиком нельзя: на нём
работает `fork()` оболочки. Но без проверки флагов процесс контейнера
мог бы вызвать `clone(CLONE_NEWUSER)` — для этого capability не
нужны, — получить в новом user namespace полный набор capability
и уже там создавать остальные namespace. Поэтому фильтр загружает
младшие 32 бита первого аргумента (`args[0]`, флаги `clone()`)
и инструкцией `BPF_JSET` проверяет, не установлен ли хоть один бит
из маски `NS_FLAGS`; если установлен — `EPERM`. С `clone3()` так
не получится: флаги лежат в `struct clone_args` в памяти процесса,
а seccomp-BPF видит только регистры. Поэтому `clone3()` получает
`ENOSYS`: glibc (`pthread_create()`, `posix_spawn()`) воспринимает
это как «ядро слишком старое» и повторяет вызов через `clone()`,
который фильтр уже умеет проверять. Так же поступает и Docker, хотя
его настоящий профиль устроен наоборот: это белый список из
примерно 350 разрешённых вызовов с проверками аргументов. Фильтр
загружается последним, и сразу после него — `execvp()`.

Родитель тем временем ждёт завершения контейнера и печатает
статистику его cgroup — пик памяти, события OOM, пик числа задач, —
а затем удаляет пустой каталог cgroup.

### Наш контейнер и настоящий

Минимальный контейнер изолирует почти всё, что изолирует Docker, но
отличий много, и каждое показывает ещё одну задачу настоящего runtime.

- **Нет user namespace.** Root контейнера — root хоста, ограниченный
  только capability, seccomp и namespace. Ошибка в любом из этих слоёв
  (уязвимость ядра, забытый `CAP_SYS_ADMIN`) отдаёт атакующему хост.
  Rootless Podman и Docker в режиме userns-remap добавляют user
  namespace: тогда uid 0 контейнера — непривилегированный uid хоста.
- **Нет LSM.** Docker применяет профиль AppArmor `docker-default`,
  который запрещает запись в `/proc/sys` и `/sys`, монтирование и
  `ptrace` наружу (глава 22).
- **Не закрыт `/proc`.** Runc монтирует поверх `/proc/kcore`,
  `/proc/keys`, `/proc/timer_list` и подобных пустые файлы, а
  `/proc/sys`, `/proc/sysrq-trigger`, `/proc/irq`, `/proc/bus` делает
  только для чтения.
- **Нет `/dev/pts` и терминала.** Docker создаёт для контейнера
  отдельный экземпляр devpts и pty-пару.
- **Init — оболочка.** Она не собирает чужих зомби; Docker с `--init`
  ставит первым процессом `tini`.
- **Нет сети.** С ключом `-n` в контейнере есть только `lo`; пару veth
  мы будем создавать в лабораторной работе руками.

Каждая из этих задач решается теми же системными вызовами, что мы
разобрали; runc — это несколько тысяч строк аккуратного кода вокруг
них, а не новый механизм ядра.

## Итоги

Контейнер — не объект ядра, а процесс, собранный из независимых
механизмов: namespace определяют, что процесс видит, cgroups — сколько
ресурсов он потребляет, а механизмы главы 22 (capability, LSM, seccomp,
`no_new_privs`) — что ему разрешено. Все контейнеры делят одно ядро,
поэтому изоляция дешёвая, но уязвимость ядра общая для всех. Сборкой
контейнера из этих частей занимается runtime в user space (runc, crun
по спецификации OCI), и все шаги — это обычные системные вызовы.

Видов namespace восемь: mount, UTS, IPC, PID, network, user, cgroup и
time; создаются флагами `CLONE_NEW*`. Семь из них задача хранит в
разделяемой структуре `nsproxy` (`task->nsproxy`), user namespace —
в `cred->user_ns`. Для PID и time в `nsproxy` лежат namespace **для
потомков** (`pid_ns_for_children`, `time_ns_for_children`), поэтому
`unshare()` и `setns()` для них меняют namespace только у будущих
детей. Каждый namespace встраивает `struct ns_common` со счётчиками
ссылок, видом, номером inode, 64-битным `ns_id` (в 7.0, не повторяется)
и таблицей `proc_ns_operations` (`get`, `put`, `install`, `owner`,
`get_parent`). В user space namespace — файлы `/proc/<pid>/ns/*` на
nsfs: номер inode идентифицирует namespace, открытый дескриптор или
bind mount держит его живым, `ioctl()` `NS_GET_*` дают вид, владельца,
родителя и идентификатор; `listns()` (6.19) перечисляет namespace,
видимые вызывающему. Число namespace ограничено sysctl
`user.max_*_namespaces` по иерархии user namespace.

`clone()` проверяет несовместимые флаги (`CLONE_NEWNS` или
`CLONE_NEWUSER` с `CLONE_FS`, `CLONE_THREAD` с новым PID или user
namespace), создаёт user namespace в `copy_creds()`, а остальные —
в `copy_namespaces()` → `create_new_namespaces()`, требуя
`CAP_SYS_ADMIN` в user namespace потомка; каждый новый namespace
запоминает этот user namespace как владельца. Поэтому с `CLONE_NEWUSER`
непривилегированный процесс может создать любые namespace. `unshare()`
делает то же для текущего процесса, неявно добавляя `CLONE_FS` и
требуя однопоточности для user namespace. `setns()` принимает файл nsfs
или pidfd (несколько namespace атомарно), строит новый `nsproxy` и
`cred`, вызывает `install()` каждого вида (обычно `CAP_SYS_ADMIN`
над целевым namespace и над своим; для mount ещё `CAP_SYS_CHROOT`) и
применяет всё в `commit_nsset()`. В нашем Docker-контейнере все такие
вызовы отвергает seccomp-профиль (или ядро из-за отсутствия
`CAP_SYS_ADMIN`), а `listns()` профиль не знает и даёт `ENOSYS`.

User namespace отображает uid и gid: ядро хранит глобальные `kuid_t`,
`make_kuid()`/`from_kuid()` переводят по таблице отрезков
`uid_gid_map` (до 5 в одной кэш-линии, до 340 с двоичным поиском),
неотображённые uid видны как 65534. Отображение пишется один раз
в `uid_map`/`gid_map`; без привилегий можно отобразить только свой uid
(для gid — после `deny` в `setgroups`, иначе сброс групп обошёл бы
отрицательные права), с `CAP_SETUID` в родителе — любые (на этом
построены `newuidmap` и `/etc/subuid`), а отображение uid 0 требует
`CAP_SETFCAP`. Создание запрещено в `chroot`, вложенность — до 32,
есть LSM-хук `userns_create`. Файловые системы `FS_USERNS_MOUNT`
монтируются в своём user namespace, а idmapped mounts переводят
владельцев на уровне точки монтирования.

PID namespace иерархичны: `struct pid` хранит номер на каждом уровне,
`alloc_pid()` выделяет их от вложенного namespace к корню, у каждого
namespace свой `idr` и свой `pid_max`; номера видны в `NSpid`
`/proc/<pid>/status`. Первый процесс — `child_reaper` с
`SIGNAL_UNKILLABLE`: он усыновляет сирот, не получает изнутри сигналов
без обработчика (снаружи — только `SIGKILL` и `SIGSTOP`), а его смерть
вызывает `zap_pid_ns_processes()`, которая запрещает новые процессы
и убивает остальных. `reboot()` в PID namespace убивает init с кодом
`SIGHUP` или `SIGINT`. `/proc` показывает процессы namespace, в котором
смонтирован.

Mount namespace создаётся копией дерева (`copy_tree()`), суперблоки
общие. Propagation (shared с peer group, slave, private, unbindable)
связывает копии; systemd делает `/` shared, поэтому контейнер первым
делом выполняет `mount --make-rprivate /`. Для namespace другого user
namespace копия становится slave и запирается `lock_mnt_tree()`
(флаги `MNT_LOCK_*`, `MNT_LOCKED`). `chroot()` меняет только корень
процесса; `pivot_root()` меняет корень namespace (не shared, новый
корень — точка монтирования), после чего старый корень отмонтируется.
UTS хранит `new_utsname`, менять его может `CAP_SYS_ADMIN` владельца.
IPC содержит таблицы System V и mqueue. Network — вся сетевая
подсистема (`struct net`), собираемая из `pernet_operations` всех
подсистем; новый namespace содержит только `lo`, связь наружу — через
veth и мост; сокет навсегда принадлежит namespace создания. Cgroup
namespace делает cgroup процесса корнем видимой иерархии (с
`CLONE_INTO_CGROUP` — целевую cgroup). Time namespace хранит смещения
`CLOCK_MONOTONIC` и `CLOCK_BOOTTIME`, задаваемые до входа первой задачи,
а vDSO прибавляет их через особую страницу данных.

Cgroups v2 — одна иерархия на файловой системе `cgroup2` (kernfs),
процесс находится ровно в одном узле. Узел — `struct cgroup`, пара
«узел, контроллер» — `css` (встроена в `mem_cgroup`, `task_group` и
т. д.), а задача ссылается на разделяемый неизменяемый `css_set` —
массив указателей на `css`, где для узла без контроллера стоит `css`
ближайшего предка. Процесс перемещается записью в `cgroup.procs`:
нужны права записи в `cgroup.procs` общего предка (основа
делегирования через владельца каталога), видимость обоих узлов при
`nsdelegate`, а в узел с включёнными для детей контроллерами
(`cgroup.subtree_control`) процессы не помещаются — правило «нет
внутренних процессов». Контроллер доступен в узле, если включён
у родителя. `CLONE_INTO_CGROUP` создаёт процесс сразу в нужной cgroup;
`cgroup.freeze`, `cgroup.kill` действуют на всё поддерево;
`cgroup.events` сообщает о пустоте.

Контроллеры встраиваются туда, где ресурс расходуется, и считают
иерархически: заряд прибавляется во всех предках с откатом при
превышении. Pids проверяет лимит в `fork()` (`EAGAIN`). Memory
учитывает анонимную память, page cache, shmem, память ядра с
`__GFP_ACCOUNT`, сокеты и swap (`struct page_counter`, пачки по 64
страницы в per-CPU запасе); при упоре в `memory.max` идёт reclaim
внутри группы, затем OOM killer только среди её процессов
(`memory.oom.group` — всех сразу); `memory.high` замедляет процесс при
возврате в user space; `memory.min`/`memory.low` защищают от reclaim.
Cpu делит время пропорционально `cpu.weight` (100 = вес 1024) и
ограничивает квотой `cpu.max` через CFS bandwidth: пул на период,
куски по 5 мс на CPU, throttling в 7.0 — по задачам при возврате в
user space. Io даёт `io.max` (blk-throttle), `io.weight` (iocost;
у BFQ — `io.bfq.weight`) и `io.latency`, а writeback учитывается по владельцу страницы.
Устройства в v2 ограничивает eBPF, а PSI (`*.pressure`) показывает, как
долго задачи группы ждали CPU, памяти и ввода-вывода. Контейнер
своими руками — это cgroup с лимитами, `clone3()` с флагами namespace
и `CLONE_INTO_CGROUP`, приватное дерево, bind mount образа, новые
`/proc`, `/sys`, `cgroup2` и `/dev`, `pivot_root()`, урезанный
bounding-набор, seccomp-фильтр и `execve()`.

## Вопросы для самопроверки

1. Почему ядро хранит namespace задачи в отдельной разделяемой
   структуре `nsproxy`, а не указателями прямо в `task_struct`? Что
   происходит с `nsproxy` при `fork()` без флагов и с одним флагом
   `CLONE_NEWUTS`?
2. Почему `unshare(CLONE_NEWPID)` не меняет PID namespace самого
   процесса, а `unshare(CLONE_NEWUTS)` меняет UTS namespace сразу?
   Что общего у PID и time namespace в этом отношении?
3. Обычный пользователь не может выполнить `unshare --net`, но может
   выполнить `unshare --user --net`. Какая проверка в
   `copy_namespaces()` или `unshare_nsproxy_namespaces()` даёт разный
   результат и почему?
4. Почему номер inode файла `/proc/<pid>/ns/net` не годится для
   долговременной идентификации namespace, а `NS_GET_ID` годится?
5. Как `ip netns add` удаётся сохранить network namespace, в котором
   не осталось ни одного процесса? Почему такой namespace не находит
   `lsns`, но находит `listns()`?
6. Непривилегированный процесс создал user namespace и хочет записать
   в `uid_map` строку `0 1000 2`. Почему ядро откажет, хотя
   `0 1000 1` разрешено?
7. Объясните на примере файла с режимом `0604`, зачем перед записью
   `gid_map` без привилегий нужно записать `deny` в `setgroups`.
8. Почему создание user namespace запрещено процессу, находящемуся
   в `chroot`?
9. Процесс в контейнере выполнил `kill -9 1`, и ничего не произошло,
   а `docker kill` с хоста контейнер убил. Какие проверки дают такую
   разницу? Что произойдёт со всеми процессами контейнера после смерти
   его init?
10. Что произойдёт, если runtime забудет выполнить
    `mount --make-rprivate /` в новом mount namespace на машине
    с systemd и затем смонтирует в контейнере tmpfs? А что вернёт
    `pivot_root()`?
11. Чем `pivot_root()` надёжнее `chroot()` для изоляции контейнера?
    Почему после `pivot_root()` старый корень отмонтируют?
12. Почему в новом network namespace есть устройство `lo` и нет больше
    ничего? Каким механизмом ядро создаёт всё состояние сети для
    нового namespace?
13. Процесс в cgroup `/a/b` читает 1 ГиБ файлов, затем переходит
    в `/a/c`. К какой cgroup отнесён page cache этих файлов и почему?
14. Почему в cgroup v2 нельзя поместить процесс в узел, у которого
    непуст `cgroup.subtree_control`? Какую проблему v1 это решает?
15. Пользователь владеет каталогом своей cgroup и её `cgroup.procs`.
    Может ли он перенести в неё процесс из соседней чужой cgroup,
    если владеет этим процессом? Какая проверка это решает?
16. Чем отличаются последствия превышения `memory.high` и
    `memory.max`? Почему рекомендуется ставить `high` чуть ниже `max`?
17. Две группы с `cpu.weight` 100 и 300 работают на загруженной
    машине; затем первая получает `cpu.max` `10000 100000`. Как
    распределится время до и после? Как изменится поведение, если
    вторая группа заснёт?
18. Почему в 7.0 throttling по `cpu.max` откладывается до возврата
    задачи в user space? Какую проблему это решает?
19. Почему seccomp-фильтр в `minicontainer` загружается последним,
    а bounding-набор урезается до него? Что было бы при обратном
    порядке?

## Лабораторные работы

Все программы собираются командой `make all` в каталоге
`examples/23-namespaces-cgroups`; `make test` проверяет то, что можно
проверить без root. Первая лабораторная выполняется в любом окружении,
в том числе внутри контейнера, и показывает изоляцию «изнутри».
Остальные требуют root на обычной машине с cgroup v2 (любой
современный дистрибутив с systemd); удобнее всего — отдельная
виртуальная машина, потому что эксперименты с лимитами памяти и
монтированием затрагивают систему.

### Лабораторная работа 1. Контейнер изнутри

**Цель.** Научиться определять по `/proc` и `/sys/fs/cgroup`, в каких
namespace и в какой cgroup работает процесс, и отличать отказ ядра от
отказа seccomp-фильтра.

**Шаги.**

1. Соберите примеры: `make -C examples/23-namespaces-cgroups all`
   и перейдите в этот каталог.
2. Посмотрите свои namespace и namespace процесса 1:
   `ls -l /proc/self/ns` и
   `for n in mnt pid net uts; do echo "$n $(readlink /proc/self/ns/$n) $(readlink /proc/1/ns/$n)"; done`.
3. Запустите `./build/nsinfo` и `lsns`. Определите по номерам inode,
   какие namespace начальные (номера вида `0xEFFFFFFx`), а какие
   созданы динамически.
4. Посмотрите отображение uid: `cat /proc/self/uid_map`.
5. Попробуйте создать namespace: `./build/nsexec -u -- hostname`,
   `./build/nsexec -U -- id`, и посмотрите системный вызов:
   `strace -f -e trace=clone ./build/nsexec -n -- true`.
6. Найдите свою cgroup: `cat /proc/self/cgroup`, `./build/cginfo`,
   `grep cgroup2 /proc/self/mountinfo`.
7. Посмотрите учёт: `head -5 /sys/fs/cgroup/memory.stat`,
   `cat /sys/fs/cgroup/memory.events /sys/fs/cgroup/pids.events`,
   `cat /sys/fs/cgroup/cpu.pressure`.
8. Найдите в `/proc/self/status` строки `NSpid` и `CapBnd`.

**Ожидаемый результат.** В нашем Docker-контейнере namespace у оболочки
и у процесса 1 совпадают — вся сессия в одном контейнере:

```text
$ for n in mnt pid net uts; do echo "$n $(readlink /proc/self/ns/$n) $(readlink /proc/1/ns/$n)"; done
mnt mnt:[4026533110] mnt:[4026533110]
pid pid:[4026533114] pid:[4026533114]
net net:[4026533116] net:[4026533116]
uts uts:[4026533112] uts:[4026533112]
$ ps -o pid,ppid,comm -p 1
    PID    PPID COMMAND
      1       0 bash
```

Процесс 1 — `bash` с родителем 0: родитель находится вне нашего PID
namespace и потому невидим. Вывод `nsinfo` и `lsns` мы разбирали в
разделе о каркасе namespace: user namespace — начальный (4026531837 =
`0xEFFFFFFD`), отображение `0 0 4294967295` — тождественное, остальные
семь namespace созданы Docker. Попытки создать namespace отклоняются:

```text
$ strace -f -e trace=clone ./build/nsexec -n -- true
clone(child_stack=0x726b2566c000, flags=CLONE_NEWNET|SIGCHLD) = -1 EPERM (Operation not permitted)
clone: Operation not permitted
```

Для `CLONE_NEWNET` без `CLONE_NEWUSER` отказ дало бы и само ядро: у нас
нет `CAP_SYS_ADMIN` (`CapEff` нулевой). Для `-U` ядро отказа не дало
бы, и `EPERM` — работа seccomp-профиля Docker. Cgroup видна как `/`
благодаря cgroup namespace, а файлы `cpu.weight` и `memory.max` в
«корне» выдают, что это не настоящий корень:

```text
$ cat /proc/self/cgroup
0::/
$ grep -E '^(NSpid|CapBnd)' /proc/self/status
NSpid:	218172
CapBnd:	00000000a80425fb
```

`NSpid` содержит один номер, потому что `/proc` смонтирован в нашем PID
namespace, а `CapBnd` — те 14 capability, которые оставляет Docker
(и наш `minicontainer`).

**Задания со звёздочкой.**

1. Найдите в `/proc/self/mountinfo` все файловые системы, которые
   Docker смонтировал в контейнер, и объясните назначение каждой.
   Какие из них только для чтения и почему?
2. Сравните `memory.current` с суммой `anon`, `file`, `kernel` и `sock`
   из `memory.stat`. Объясните расхождение.
3. Откройте файл `/proc/self/ns/net` в одной программе и передайте
   дескриптор через UNIX-сокет (глава 13) другой; проверьте, что
   `NS_GET_ID` у обоих совпадает. Что держит namespace живым?

### Лабораторная работа 2. Namespaces своими руками

**Цель.** Создать namespace разных видов вручную, увидеть в действии
`pid_for_children`, смерть init PID namespace, mount propagation
и network namespace, связанный парой veth.

**Шаги.**

1. Создайте user namespace без привилегий и посмотрите на себя
   изнутри:
   `unshare --user --map-root-user sh -c 'id; cat /proc/self/uid_map /proc/self/setgroups; ls -ln /etc/shadow'`.
2. Дальше работайте от root (`sudo -i`). Создайте новые PID, mount и
   UTS namespace программой `nsexec`:
   `./build/nsexec -p -P -h lab -- sh -c 'hostname; echo $$; ps -o pid,ppid,comm'`.
3. Проверьте смерть init. В одном терминале:
   `./build/nsexec -p -P -- sh -c 'sleep 1000 & sleep 1000 & exec sleep 2000'`.
   В другом найдите процессы (`pgrep -a sleep`), убейте с хоста init
   namespace (`kill -9 <PID процесса sleep 2000>`) и проверьте, что
   остальные `sleep` тоже исчезли.
4. Посмотрите propagation. Проверьте, что корень shared:
   `grep ' / / ' /proc/self/mountinfo`. Затем
   `unshare --mount --propagation unchanged sh -c 'mount -t tmpfs lab /mnt'`
   и `grep ' /mnt ' /proc/self/mountinfo` на хосте. Отмонтируйте:
   `umount /mnt`. Повторите с `--propagation private`.
5. Создайте network namespace и соедините его с хостом:

   ```text
   # ip netns add lab
   # ip netns exec lab ip -br link
   # ip link add veth-host type veth peer name veth-lab netns lab
   # ip addr add 10.200.0.1/24 dev veth-host
   # ip link set veth-host up
   # ip netns exec lab ip addr add 10.200.0.2/24 dev veth-lab
   # ip netns exec lab ip link set veth-lab up
   # ip netns exec lab ip link set lo up
   # ip netns exec lab ping -c 2 10.200.0.1
   # ls -l /run/netns/lab; grep netns /proc/self/mountinfo
   # ip netns del lab
   ```

**Ожидаемый результат.** В шаге 1 пользователь становится root только
внутри:

```text
$ unshare --user --map-root-user sh -c 'id; cat /proc/self/uid_map /proc/self/setgroups; ls -ln /etc/shadow'
uid=0(root) gid=0(root) groups=0(root),65534(nogroup)
         0       1000          1
deny
-rw-r----- 1 65534 65534 1123 Nov 30 10:02 /etc/shadow
```

Дополнительные группы пользователя (например, `sudo`) не отображены
и видны как 65534; `setgroups` запрещён, потому что `unshare` писал
`gid_map` без привилегий. В шаге 2 оболочка — init нового PID namespace:

```text
# ./build/nsexec -p -P -h lab -- sh -c 'hostname; echo $$; ps -o pid,ppid,comm'
lab
1
    PID    PPID COMMAND
      1       0 sh
      2       1 ps
```

Без ключа `-P` `ps` показал бы все процессы хоста: старый `/proc`
смонтирован в PID namespace хоста. В шаге 3 после `kill -9` init все
`sleep` в namespace исчезают сразу: `zap_pid_ns_processes()` послала им
`SIGKILL`. В шаге 4 с `--propagation unchanged` tmpfs, смонтированный
внутри, появляется и на хосте:

```text
# grep ' / / ' /proc/self/mountinfo
29 1 259:2 / / rw,relatime shared:1 - ext4 /dev/nvme0n1p2 rw,errors=remount-ro
# unshare --mount --propagation unchanged sh -c 'mount -t tmpfs lab /mnt'
# grep ' /mnt ' /proc/self/mountinfo
612 29 0:84 / /mnt rw,relatime shared:312 - tmpfs lab rw,inode64
```

Новый namespace был копией shared-дерева, его `/` входил в peer group
`shared:1` вместе с корнем хоста, и монтирование распространилось.
С `--propagation private` (значение `unshare` по умолчанию) на хосте
ничего не появится. В шаге 5 в новом namespace сначала есть только
`lo` в состоянии DOWN; после настройки пары veth `ping` проходит,
а `/run/netns/lab` — точка монтирования файла nsfs:

```text
# ip netns exec lab ip -br link
lo               DOWN           00:00:00:00:00:00 <LOOPBACK>
# ip netns exec lab ping -c 2 10.200.0.1
PING 10.200.0.1 (10.200.0.1) 56(84) bytes of data.
64 bytes from 10.200.0.1: icmp_seq=1 ttl=64 time=0.061 ms
64 bytes from 10.200.0.1: icmp_seq=2 ttl=64 time=0.043 ms

--- 10.200.0.1 ping statistics ---
2 packets transmitted, 2 received, 0% packet loss, time 1027ms
rtt min/avg/max/mdev = 0.043/0.052/0.061/0.009 ms
# ls -l /run/netns/lab
-r--r--r-- 1 root root 0 Dec 26 12:14 /run/netns/lab
# grep netns /proc/self/mountinfo
598 30 0:4 net:[4026532764] /run/netns/lab rw - nsfs nsfs rw
```

**Задания со звёздочкой.**

1. Создайте time namespace со сдвигом `CLOCK_BOOTTIME` на 10 дней
   (`unshare --time --boottime 864000 --fork uptime`) и объясните,
   почему без `--fork` сдвиг не действует на саму команду.
2. Войдите в network namespace `lab` из шага 5 программой на C через
   `setns()` и создайте там сокет; вернитесь в исходный namespace
   и покажите, что сокет остался привязан к `lab`.
3. Выполните `unshare --user --map-root-user --mount` и попробуйте
   отмонтировать что-нибудь из унаследованных точек монтирования,
   например `/proc`. Какую ошибку вы получите и какой флаг из
   `lock_mnt_tree()` за неё отвечает?

### Лабораторная работа 3. Лимиты cgroup v2

**Цель.** Увидеть, как срабатывают лимиты `pids.max`, `memory.max`,
`memory.high` и `cpu.max`, и где ядро сообщает об этом.

**Шаги.**

1. От root создайте узел и проверьте доступные контроллеры:
   `mkdir /sys/fs/cgroup/lab && cat /sys/fs/cgroup/lab/cgroup.controllers`.
2. Ограничьте число задач и запустите `spawn`:

   ```text
   # echo 10 > /sys/fs/cgroup/lab/pids.max
   # sh -c 'echo $$ > /sys/fs/cgroup/lab/cgroup.procs; exec ./build/spawn 20'
   # cat /sys/fs/cgroup/lab/pids.events
   # dmesg | tail -2
   ```

3. Ограничьте память и запустите `memhog`:

   ```text
   # echo 64M > /sys/fs/cgroup/lab/memory.max
   # echo 0 > /sys/fs/cgroup/lab/memory.swap.max
   # sh -c 'echo $$ > /sys/fs/cgroup/lab/cgroup.procs; exec ./build/memhog 200'
   # cat /sys/fs/cgroup/lab/memory.events
   # dmesg | grep -A1 'oom-kill' | tail -2
   ```

4. Замените жёсткий лимит мягким: `echo max > .../memory.max`,
   `echo 64M > .../memory.high`, снова запустите `memhog 200` под
   `time` и сравните время с запуском без лимитов. Посмотрите
   `memory.events` (поле `high`) и `memory.pressure`.
5. Ограничьте процессор 20% одного CPU и запустите `spin`:

   ```text
   # echo '20000 100000' > /sys/fs/cgroup/lab/cpu.max
   # sh -c 'echo $$ > /sys/fs/cgroup/lab/cgroup.procs; exec ./build/spin 3'
   # grep -E 'nr_periods|nr_throttled|throttled_usec' /sys/fs/cgroup/lab/cpu.stat
   ```

6. Удалите узел: `rmdir /sys/fs/cgroup/lab` (он должен быть пуст).

**Ожидаемый результат.** Оболочка `sh` переносит в узел сама себя
и заменяется на `spawn` через `exec`, так что первая задача узла —
сам `spawn`, и детей получится девять:

```text
# sh -c 'echo $$ > /sys/fs/cgroup/lab/cgroup.procs; exec ./build/spawn 20'
fork #10: Resource temporarily unavailable
created 9 of 20 children
# cat /sys/fs/cgroup/lab/pids.events
max 1
# dmesg | tail -2
[ 5123.441902] cgroup: fork rejected by pids controller in /lab
```

`EAGAIN` от `pids_try_charge()` превращается в сообщение «Resource
temporarily unavailable»; `pids.events` и журнал ядра фиксируют
событие (сообщение в журнал выводится один раз). С лимитом памяти
`memhog` погибает от OOM killer группы:

```text
# sh -c 'echo $$ > /sys/fs/cgroup/lab/cgroup.procs; exec ./build/memhog 200'
touched 16 MiB
touched 32 MiB
touched 48 MiB
Killed
# cat /sys/fs/cgroup/lab/memory.events
low 0
high 0
max 186
oom 1
oom_kill 1
oom_group_kill 0
sock_throttled 0
# dmesg | grep -A1 'oom-kill' | tail -2
[ 5187.009133] oom-kill:constraint=CONSTRAINT_MEMCG,nodemask=(null),cpuset=/,mems_allowed=0,oom_memcg=/lab,task_memcg=/lab,task=memhog,pid=6012,uid=0
[ 5187.009171] Memory cgroup out of memory: Killed process 6012 (memhog) total-vm:68236kB, anon-rss:64860kB, file-rss:1280kB, shmem-rss:0kB, UID:0 pgtables:172kB oom_score_adj:0
```

`max 186` — столько раз заряд упирался в лимит и запускал reclaim
в группе; освобождать было нечего (swap запрещён, page cache почти
нет), и дело дошло до OOM (`constraint=CONSTRAINT_MEMCG`). Остальная
система не пострадала. С `memory.high` процесс доходит до конца, но
заметно медленнее: на каждом возврате в user space выше лимита его
усыпляют и заставляют освобождать память, в `memory.events` растёт
поле `high`, а в `memory.pressure` — время ожидания. Поскольку swap
мы запретили, а page cache у `memhog` нет, освободить ничего нельзя,
и группа распухнет выше `high`: мягкий лимит лишь притормаживает.
С квотой процессора `spin` получает свою долю:

```text
# sh -c 'echo $$ > /sys/fs/cgroup/lab/cgroup.procs; exec ./build/spin 3'
wall 3.00 s, cpu 0.60 s, share 20%
# grep -E 'nr_periods|nr_throttled|throttled_usec' /sys/fs/cgroup/lab/cpu.stat
nr_periods 30
nr_throttled 30
throttled_usec 2397311
```

Каждый из 30 периодов по 100 мс группа исчерпала свои 20 мс и провела
остальные ~80 мс throttled, что и даёт около 2,4 секунды ожидания.

**Задания со звёздочкой.**

1. Создайте два узла с `cpu.weight` 100 и 300, запустите в каждом по
   `spin 10` на одном CPU (`taskset -c 0`) и проверьте доли. Повторите
   без `taskset` на многоядерной машине и объясните результат.
2. Запустите `memhog` с `memory.max` 64M, не запрещая swap
   (`memory.swap.max` = `max`). Что изменится в поведении? Что покажут
   `memory.swap.current` и `memory.events`?
3. Создайте в `lab` дочерние узлы, включите для них `memory`
   в `cgroup.subtree_control` и попробуйте поместить процесс в `lab`.
   Объясните ошибку. Затем поэкспериментируйте с `memory.oom.group`.
4. Запустите долгую команду через
   `systemd-run --user --scope -p MemoryMax=100M` и найдите её cgroup
   в `/proc/<pid>/cgroup`. Кто владеет этим каталогом и почему
   пользователь может в нём что-то менять?

### Лабораторная работа 4. Контейнер своими руками

**Цель.** Собрать работающий контейнер из namespace, cgroup,
`pivot_root()`, урезанных capability и seccomp-фильтра, проверить
изнутри каждый слой изоляции и подключить контейнер к сети с хоста.

**Шаги.**

1. Соберите корневую файловую систему (root не нужен):
   `./mkrootfs.sh /tmp/rootfs` и посмотрите, что в ней лежит:
   `find /tmp/rootfs -maxdepth 2 | head`.
2. От root запустите контейнер с лимитами: 64 МиБ памяти, 32 задачи,
   половина CPU, новый network namespace и имя хоста `box`:
   `./build/minicontainer -m 64M -p 32 -c 50 -n -h box /tmp/rootfs /bin/sh`.
   Запомните PID, который напечатает программа.
3. Внутри контейнера выполните: `hostname; echo $$; ps -o pid,ppid,comm`,
   `ls /`, `cat /proc/self/cgroup`,
   `cat /sys/fs/cgroup/memory.max /sys/fs/cgroup/pids.max /sys/fs/cgroup/cpu.max`,
   `grep Cap /proc/self/status`, `ip -br link`.
4. Проверьте ограничения: `mount -t tmpfs x /tmp`, `hostname other`,
   и запуск 40 фоновых процессов:
   `i=0; while [ $i -lt 40 ]; do sleep 100 & i=$((i+1)); done`.
5. Во втором терминале на хосте (PID из шага 2 — `$P`) создайте пару
   veth и настройте её конец в контейнере через `nsenter`, потому что
   у самого контейнера нет `CAP_NET_ADMIN`:

   ```text
   # ip link add veth-box type veth peer name eth0 netns $P
   # ip addr add 10.200.1.1/24 dev veth-box && ip link set veth-box up
   # nsenter --target $P --net ip addr add 10.200.1.2/24 dev eth0
   # nsenter --target $P --net ip link set eth0 up
   # nsenter --target $P --net ip link set lo up
   # ping -c 1 10.200.1.2
   # cat /proc/$P/cgroup; ls -l /proc/$P/ns/pid /proc/$$/ns/pid
   ```

6. Снова в контейнере: `ip -br addr`. Затем `exit` и посмотрите
   статистику, которую напечатает родитель.

**Ожидаемый результат.** Контейнер стартует с оболочкой как PID 1:

```text
# ./build/minicontainer -m 64M -p 32 -c 50 -n -h box /tmp/rootfs /bin/sh
minicontainer: pid 7344, cgroup /sys/fs/cgroup/minict.7343
# hostname; echo $$; ps -o pid,ppid,comm
box
1
    PID    PPID COMMAND
      1       0 sh
      3       1 ps
# ls /
bin  dev  etc  lib64  proc  root  sys  tmp  usr
# cat /proc/self/cgroup
0::/
# cat /sys/fs/cgroup/memory.max /sys/fs/cgroup/pids.max /sys/fs/cgroup/cpu.max
67108864
32
50000 100000
# grep Cap /proc/self/status
CapInh:	0000000000000000
CapPrm:	00000000a80425fb
CapEff:	00000000a80425fb
CapBnd:	00000000a80425fb
CapAmb:	0000000000000000
# ip -br link
lo               DOWN           00:00:00:00:00:00 <LOOPBACK>
```

Каждая строка подтверждает один слой. Имя хоста — из нового UTS
namespace, номер 1 — из нового PID namespace (номер 2 занял
`hostname`, уже завершившийся). В корне только содержимое образа:
после `pivot_root()` и отсоединения `.oldroot` хоста не видно. Cgroup
видна как `/`, но в ней лежат наши лимиты: корень cgroup namespace —
узел `minict.7343`. После `execve()` у root остались ровно 14
capability bounding-набора, а в сети — только `lo`. Ограничения
срабатывают:

```text
# mount -t tmpfs x /tmp
mount: /tmp: permission denied.
# hostname other
hostname: you must be root to change the host name
# i=0; while [ $i -lt 40 ]; do sleep 100 & i=$((i+1)); done
sh: 1: Cannot fork
sh: 1: Cannot fork
...
```

`mount` и `sethostname()` требуют `CAP_SYS_ADMIN`, которой больше нет
(сообщение `hostname` вводит в заблуждение: мы root, но без нужной
capability). Оболочка смогла запустить 31 процесс `sleep`, а дальше
`fork()` получил `EAGAIN` от контроллера pids. После настройки veth
с хоста:

```text
# ip -br addr
lo               UNKNOWN        127.0.0.1/8 ::1/128
eth0@if15        UP             10.200.1.2/24 fe80::5c1e:3aff:fe2b:71d4/64
# exit
minicontainer: exited, status 0
  memory.peak: 9785344
  memory.events: oom 0
  memory.events: oom_kill 0
  memory.events: oom_group_kill 0
  pids.peak: 32
```

Пик памяти — около 9 МиБ (оболочка, `ps`, `ip` и 31 `sleep`), пик
задач упёрся ровно в лимит. Когда оболочка-init вышла,
`zap_pid_ns_processes()` убила оставшиеся `sleep`, network namespace
исчез вместе с последним процессом (и унёс с собой пару veth: удаление
одного конца удаляет и второй), а родитель удалил опустевшую cgroup.

**Задания со звёздочкой.**

1. Добавьте в `minicontainer` ключ `-U`: новый user namespace с
   отображением `0 <ваш uid> 1`, запишите `uid_map`, `setgroups` и
   `gid_map` из родителя (как в `nsexec`) и добейтесь запуска без root.
   Какие шаги перестали работать и почему (подсказка: cgroup,
   устройства в `/dev`, sysfs)?
2. Замените bind mount каталога образа на overlayfs: нижний слой —
   `/tmp/rootfs` только для чтения, верхний — tmpfs. Убедитесь, что
   изменения внутри контейнера не попадают в `/tmp/rootfs`.
3. Запустите внутри контейнера `memhog 100` и объясните, чем
   закончится и что напечатает родитель. Затем сделайте так, чтобы
   при OOM погибал весь контейнер целиком.
4. Соберите корень контейнера из настоящего дистрибутива:
   `.cache/tools/apk.static` умеет устанавливать пакеты Alpine
   в произвольный каталог (`--root`, `--initdb`, глава 25). Сравните
   получившийся корень с тем, что даёт `mkrootfs.sh`.
