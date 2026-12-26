# VFS

## Общая картина

Программа открывает `/etc/hostname`, читает из него байты и закрывает.
Тот же самый код без единого изменения прочитает файл на ext4, на XFS, на
сетевой NFS, в tmpfs, текст из `/proc/self/status`, который ядро
формирует в момент чтения, и поток байтов из `/dev/urandom`, за которым
вообще нет никакого хранилища. Программа об этом не знает и знать не должна:
для неё всё это — файлы (file), и работает она с ними одними и теми же
системными вызовами (system call) `open()`, `read()`, `write()`, `close()`.
Слой ядра (kernel), который делает это возможным, называется VFS — virtual
file system switch, виртуальная файловая система. Это не файловая система
(file system) в обычном смысле: на диске VFS ничего не хранит. Это общий
каркас, в который встраиваются настоящие файловые системы, и общий код,
который выполняет всю работу, одинаковую для них всех.

VFS стоит между системными вызовами и конкретными файловыми системами.
Сверху к ней приходят вызовы с именами файлов и номерами file descriptor;
снизу она обращается к драйверу (driver) файловой системы через таблицы функций,
которые этот драйвер заполнил при регистрации. Всё, что можно сделать один
раз для всех файловых систем, VFS делает сама: разбирает путь по
компонентам, проверяет права, кэширует результаты поиска имён, ведёт
таблицы открытых файлов процессов (process), считает ссылки, следит за
точками монтирования (mount point). Конкретной файловой системе остаётся только то, что
зависит от формата хранения: найти имя в каталоге (directory) на диске,
прочитать inode, записать данные.

Свою модель мира VFS описывает четырьмя видами объектов. Каждый из них — это
структура в памяти (memory) ядра, и у каждого есть таблица операций,
которую заполняет файловая система.

- **Суперблок** (superblock, `struct super_block`) — один экземпляр смонтированной
  файловой системы: конкретный раздел ext4, конкретный экземпляр tmpfs.
  Хранит общие параметры (размер блока, флаги, корень) и операции уровня
  всей файловой системы (`super_operations`): создать inode, записать его,
  сбросить всё на диск.
- **Inode** (`struct inode`) — один файловый объект: обычный файл, каталог,
  символическая ссылка, устройство (device), FIFO, сокет. Это метаданные
  файла (тип, права, владелец, размер, время, число жёстких ссылок) и
  указатели на операции с ним. У inode нет имени: имя — не свойство файла,
  а запись в каталоге.
- **Dentry** (`struct dentry`, directory entry) — одно имя в одном
  каталоге: связь «в каталоге с таким-то dentry есть имя `hostname`, и оно
  указывает на такой-то inode». Dentry собираются в дерево, повторяющее
  дерево каталогов, и кэшируются в dcache — кэше имён, благодаря которому
  повторный поиск пути не трогает диск. Dentry может быть и negative —
  запомненным фактом «такого имени нет».
- **File** (`struct file`) — один открытый файл: результат конкретного
  вызова `open()`. Хранит текущую позицию чтения-записи, флаги открытия
  (`O_RDONLY`, `O_APPEND`, `O_NONBLOCK`…) и таблицу `file_operations` —
  функции `read_iter`, `write_iter`, `mmap`, `ioctl` и прочие, которые
  вызывает VFS.

К ним добавляются два объекта, которые связывают файловые системы с
процессами. **Mount** (`struct mount` со встроенной `struct vfsmount`) —
факт «такой-то суперблок подключён в такую-то точку дерева каталогов».
Из mount собирается единое дерево, которое видит процесс: корень на одном
разделе, `/home` на другом, `/proc` — на procfs. Пара «mount + dentry»
(`struct path`) однозначно задаёт место в этом дереве. И **таблица file
descriptor** процесса (`struct files_struct`): массив указателей на
`struct file`, где индекс — то самое маленькое целое число, которое
возвращает `open()`. File descriptor — это номер ячейки в таблице открытых
файлов процесса; сам он ничего не хранит, все сведения об открытом файле
лежат в `struct file`, на которую ячейка указывает.

Вот как эти объекты связаны, когда процесс держит открытым один файл:

```text
 task_struct (процесс)
   │ ->files                      ->fs: root, pwd (struct path)
   ▼
 files_struct ── fdtable: fd[0] fd[1] fd[2] fd[3]
                                              │
                                              ▼
                                        struct file
                                        f_pos, f_flags, f_mode
                                        f_op ──────────▶ file_operations
                                        f_path = { mnt, dentry }
                                           │        │
                    ┌──────────────────────┘        │
                    ▼                               ▼
              struct mount                   struct dentry "hostname"
              (vfsmount: mnt_root,           d_parent ─▶ dentry "etc" ─▶ "/"
               mnt_sb)                       d_inode
                    │                               │
                    │                               ▼
                    │                        struct inode
                    │                        i_mode, i_size, i_nlink
                    │                        i_op, i_fop, i_mapping
                    ▼                               │ i_sb
              struct super_block ◀──────────────────┘
              s_type (ext4), s_root, s_op
```

Связи идут в одну сторону: file знает свой dentry и mount, dentry — свой
inode и родителя, inode — свой суперблок. Поэтому один inode может иметь
несколько dentry (жёсткие ссылки — несколько имён одного файла), а один
dentry — множество `struct file` (каждый `open()` создаёт новую). Один
`struct file` может стоять в нескольких ячейках таблицы descriptor и
даже в таблицах разных процессов — после `dup()` или `fork()`, и тогда
позиция в файле у них общая.

Глава разбирает эту конструкцию в таком порядке. Сначала мы поговорим о том,
зачем вообще нужен общий слой и как в C устроена его «объектная» модель:
структура с данными плюс указатель на таблицу функций. Затем пройдём по
объектам снизу вверх: суперблок и регистрация типа файловой системы, inode
и inode cache, dentry и dcache с его хеш-таблицей и negative dentry,
`struct file` с подсчётом ссылок и отложенным закрытием. Дальше — таблица
file descriptor процесса: как ядро выбирает наименьший свободный номер, как
таблица растёт, как по номеру без блокировок находится `struct file`, что
делят между собой процессы после `fork()`.

Центральная часть главы — путь вызова `open()` от строки пути до нового
номера descriptor:

```text
 open("/etc/hostname", O_RDONLY)
   │
   ▼
 do_sys_openat2()
   │ build_open_flags(): флаги → права доступа, намерения
   │ getname(): копирование пути из user space
   │ get_unused_fd_flags(): резерв номера в таблице
   ▼
 do_file_open() → path_openat()
   │ alloc_empty_file(): новая struct file
   │ path_init(): старт от корня или текущего каталога
   │ link_path_walk(): компонент за компонентом
   │    lookup_fast() — dcache, без блокировок (RCU-walk)
   │    lookup_slow() — ->lookup() файловой системы
   │    точки монтирования, «..», символические ссылки
   │ open_last_lookups(): последний компонент, O_CREAT
   │ do_open() → vfs_open() → do_dentry_open()
   │    f_op = inode->i_fop, вызов f_op->open()
   ▼
 fd_install(): struct file в ячейку таблицы
   │
   ▼
 номер descriptor возвращается программе
```

Поиск пути (path lookup) — самая нагруженная часть VFS: его выполняет
каждый `open()`, `stat()`, `execve()`, `unlink()`. Поэтому он сделан в двух
режимах. Быстрый RCU-walk проходит путь по dcache, не беря ни одной
блокировки (lock) и не меняя ни одного счётчика ссылок, и только проверяет
по счётчикам последовательности, что за время прохода ничего не изменилось.
Если что-то помешало — имени нет в кэше, файловая система требует
проверки, кто-то параллельно переименовал каталог, — поиск переходит в
медленный REF-walk со ссылками и блокировками или начинается заново. Мы
разберём оба режима, переход между ними, обработку символических ссылок,
`..` и пересечение точек монтирования, а также `openat2()` с флагами
`RESOLVE_*`, которые дают программе управлять этим процессом.

Затем — `read()` и `write()`. Здесь VFS делает немного, но важное: находит
`struct file` по номеру, при необходимости блокирует позицию в файле,
проверяет режим открытия и границы, а потом вызывает `f_op->read_iter` или
`f_op->read` — функцию, которую дала файловая система или драйвер. Что
происходит дальше в обычной дисковой файловой системе — page cache,
readahead, writeback — разобрано в главе 11; здесь нас интересует граница:
где кончается общий код и начинается конкретный.

Последняя большая тема — монтирование. Мы увидим, что дерево каталогов,
которое видит процесс, — это не одно дерево dentry, а дерево mount, в
каждом узле которого своё дерево dentry, и что path lookup, дойдя до
каталога, на который что-то смонтировано, «проваливается» в корень
смонтированной файловой системы через хеш-таблицу mount. Разберём, что
делает `mount(2)` и новые вызовы `fsopen()`/`fsmount()`/`move_mount()`,
как устроены bind mount, propagation и mount namespace, и как всё это
читать из `/proc/self/mountinfo`.

Граница user space и ядра в этой главе проходит по системным вызовам:
всё, что программа знает об открытых файлах, — это номера descriptor и
пути-строки. Ни одна структура из схемы выше не видна программе прямо, но
почти каждую можно наблюдать косвенно: `/proc/PID/fd` и `/proc/PID/fdinfo`
показывают таблицу descriptor, `stat()` — поля inode, `/proc/sys/fs/` —
счётчики dcache и открытых файлов, `/proc/PID/mountinfo` — дерево mount.
Этим мы и будем пользоваться в примерах и лабораторных.

## Зачем нужен VFS

### Много файловых систем, один интерфейс

Представим ядро без общего слоя. Каждая файловая система реализует свой
`open()`: разбирает путь, проверяет права, ищет имена, заводит структуру
открытого файла, выдаёт номер. Этот код почти одинаков для ext4, XFS
и NFS, но был бы написан трижды, и трижды в нём были бы свои ошибки.
Хуже того, путь `/home/user/mnt/data/file` пересекает несколько файловых
систем: корень лежит на одном разделе, `/home` — на другом, `mnt` — на
сетевом ресурсе. Какая из файловых систем должна разбирать такой путь,
и как ей передать разбор соседке, если они ничего друг о друге не знают?
Ответ возможен только один: путь разбирает общий код, а файловые системы
отвечают на узкие вопросы — «есть ли в этом каталоге имя `data`» и
«прочитай столько-то байтов с такого-то смещения».

Эту идею впервые воплотила Sun в 1985 году: интерфейс vnode/VFS в SunOS
появился, чтобы рядом с локальной UFS могла работать сетевая NFS. Linux
унаследовал саму идею, но не терминологию: у нас вместо vnode — inode,
а кэш имён (dentry) выделен в отдельный вид объектов, чего в классическом
vnode-интерфейсе не было. Сегодня в ядре 7.0 зарегистрированы десятки
файловых систем; список тех, что загружены в работающее ядро, лежит
в `/proc/filesystems`:

```text
$ head -16 /proc/filesystems
nodev	sysfs
nodev	tmpfs
nodev	proc
nodev	cgroup
nodev	cgroup2
nodev	devtmpfs
nodev	configfs
nodev	debugfs
nodev	tracefs
nodev	securityfs
nodev	sockfs
nodev	bpf
nodev	pipefs
nodev	ramfs
nodev	hugetlbfs
nodev	devpts
$ grep -c . /proc/filesystems; grep -vc nodev /proc/filesystems
32
6
```

Из 32 файловых систем только шесть (ext2, ext3, ext4, squashfs, vfat,
fuseblk) работают поверх блочного устройства; остальные помечены `nodev`
— им устройство не нужно. Одни хранят данные в памяти (tmpfs, ramfs),
другие показывают внутренние структуры ядра (proc, sysfs, cgroup2,
debugfs), третьи вообще не монтируются пользователем и существуют только
внутри ядра: sockfs даёт inode каждому сокету, pipefs — каждому pipe
(см. главу 13), bpf — объектам BPF. Через `stat -f` видно, что разные
каталоги одной системы обслуживают разные файловые системы:

```text
$ for p in / /proc /dev /sys .; do stat -f -c '%-6n %-10T magic=0x%t' $p; done
/      overlayfs  magic=0x794c7630
/proc  proc       magic=0x9fa0
/dev   tmpfs      magic=0x1021994
/sys   sysfs      magic=0x62656572
.      ext2/ext3  magic=0xef53
```

`stat -f` вызывает `statfs(2)`, и VFS передаёт его в
`super_operations->statfs` той файловой системы, на которой лежит путь.
Число в колонке magic — поле `s_magic` суперблока: каждая файловая система
записывает туда свою константу (`0xef53` — общая для ext2/3/4, отсюда
неточная подпись `ext2/ext3`). Корень здесь — overlayfs, потому что
примеры книги выполняются в контейнере; это тоже файловая система для VFS,
только собранная из нескольких слоёв других файловых систем (см. главу 15).

### Всё есть файл

Раз VFS умеет вызывать чужие функции `read` и `write` через таблицу
указателей, ничто не требует, чтобы за этими функциями был диск. Драйвер
терминала, генератор случайных чисел, pipe, сокет, счётчик eventfd,
таймер (timer) timerfd — все они дают ядру свою таблицу `file_operations`
и получают в обмен возможность быть открытыми, прочитанными,
переданными через `fork()` и `SCM_RIGHTS`, отслеживаемыми через `poll()`
и `epoll`. Знаменитый принцип UNIX «всё есть файл» в Linux реализован
именно так: не «всё лежит на диске», а «всё доступно через `struct file`
и её таблицу операций».

Посмотрим на открытые файлы самой команды `ls`:

```text
$ ls -l /proc/self/fd/
total 0
lr-x------ 1 claudeuser claudegroup 64 Dec 25 20:00 0 -> /dev/null
l-wx------ 1 claudeuser claudegroup 64 Dec 25 20:00 1 -> pipe:[1362425]
l-wx------ 1 claudeuser claudegroup 64 Dec 25 20:00 2 -> pipe:[1362425]
lr-x------ 1 claudeuser claudegroup 64 Dec 25 20:00 3 -> /proc/168167/fd
```

Descriptor 0 — символьное устройство `/dev/null` на tmpfs; 1 и 2 — один
и тот же pipe (номер в скобках — номер inode в pipefs; у pipe нет пути,
и ядро показывает вместо него синтетическое имя); 3 — каталог в procfs,
который `ls` открыл, чтобы прочитать его содержимое. Четыре совершенно
разных объекта, и для `ls` разница между ними только в том, что из
одного он читает, а в другой пишет.

### Объекты и таблицы операций

Ядро написано на C, но VFS устроена объектно-ориентированно. Каждый
объект VFS — структура, в которой лежат общие для всех файловых систем
данные и указатель на таблицу операций: структуру из указателей на
функции. У суперблока это `s_op` (`struct super_operations`), у inode —
`i_op` (`struct inode_operations`) и `i_fop` (`struct file_operations`,
которую получит каждый открытый файл этого inode), у dentry — `d_op`
(`struct dentry_operations`), у открытого файла — `f_op`. Общий код
никогда не знает, с какой файловой системой работает; он вызывает,
например, `file->f_op->read_iter(...)`, и попадает в ext4, в tmpfs или
в драйвер — в зависимости от того, кто заполнил таблицу.

Вот как выглядит таблица операций открытого файла ext4:

```c
// linux: fs/ext4/file.c
const struct file_operations ext4_file_operations = {
	.llseek		= ext4_llseek,
	.read_iter	= ext4_file_read_iter,
	.write_iter	= ext4_file_write_iter,
	.iopoll		= iocb_bio_iopoll,
	.unlocked_ioctl = ext4_ioctl,
	/* ... */
	.mmap_prepare	= ext4_file_mmap_prepare,
	.open		= ext4_file_open,
	.release	= ext4_release_file,
	.fsync		= ext4_sync_file,
	.get_unmapped_area = thp_get_unmapped_area,
	.splice_read	= ext4_file_splice_read,
	.splice_write	= iter_file_splice_write,
	.fallocate	= ext4_fallocate,
	/* ... */
	.setlease	= generic_setlease,
};
```

А вот таблица `/dev/null`:

```c
// linux: drivers/char/mem.c
static const struct file_operations null_fops = {
	.llseek		= null_lseek,
	.read		= read_null,
	.write		= write_null,
	.read_iter	= read_iter_null,
	.write_iter	= write_iter_null,
	.splice_write	= splice_write_null,
	.uring_cmd	= uring_cmd_null,
};
```

```c
// linux: drivers/char/mem.c
static ssize_t read_null(struct file *file, char __user *buf,
			 size_t count, loff_t *ppos)
{
	return 0;
}

static ssize_t write_null(struct file *file, const char __user *buf,
			  size_t count, loff_t *ppos)
{
	return count;
}
```

Разница в том, что в таблице заполнено. ext4 реализует почти всё,
что умеет обычный файл: позиционирование, чтение и запись через
итераторы, `mmap`, `fsync`, `fallocate`. `/dev/null` — две строчки по
сути: чтение всегда возвращает 0 (конец файла), запись всегда
«записывает» всё, ничего никуда не кладя. Незаполненные поля равны
`NULL`, и VFS проверяет их перед вызовом: если у файла нет `.mmap`
и `.mmap_prepare`, `mmap()` вернёт `ENODEV`; если нет `.fsync` — `fsync()`
вернёт `EINVAL`. Так файловая система или драйвер выражает, какие операции
поддерживает.

Заметим, что у `null_fops` заполнены оба варианта чтения — `.read` и
`.read_iter`. Это два поколения интерфейса: `.read` получает один буфер
user space, `.read_iter` — итератор по нескольким буферам любого вида
(user space, страницы (page) памяти ядра, pipe). Мы вернёмся к ним в разделе о чтении
и записи.

Вторая половина объектной модели — «наследование». Файловой системе
почти всегда нужно хранить в inode свои данные: ext4 держит номера блоков,
флаги экстентов, состояние журнала. Для этого она не добавляет указатель
на свою структуру, а встраивает `struct inode` внутрь своей:

```c
// linux: fs/ext4/ext4.h
static inline struct ext4_inode_info *EXT4_I(struct inode *inode)
{
	return container_of(inode, struct ext4_inode_info, vfs_inode);
}
```

`struct ext4_inode_info` содержит поле `struct inode vfs_inode`. VFS
передаёт функциям ext4 указатель на `struct inode`, а ext4 по нему
макросом `container_of()` (вычитание смещения поля из адреса) получает
свою объемлющую структуру. Выделяет такой объект тоже файловая система:
общая функция `alloc_inode()` спрашивает её через таблицу суперблока.

```c
// linux: fs/inode.c
struct inode *alloc_inode(struct super_block *sb)
{
	const struct super_operations *ops = sb->s_op;
	struct inode *inode;

	if (ops->alloc_inode)
		inode = ops->alloc_inode(sb);
	else
		inode = alloc_inode_sb(sb, inode_cachep, GFP_KERNEL);
	/* ... */
```

Если у файловой системы есть `alloc_inode` (у ext4 это `ext4_alloc_inode()`,
выделяющая `ext4_inode_info` из собственного slab-кэша `ext4_inode_cache`,
см. главу 10), VFS получает `struct inode`, встроенную в большую
структуру. Если нет — VFS выделяет «голый» inode из общего кэша
`inode_cachep`. Тот же приём используют `struct super_block` (через
`s_fs_info`), `struct file` (через `private_data`) и сокеты: базовый
объект плюс частная часть, связанные указателем или вложением.

## Суперблок и тип файловой системы

### `file_system_type`: регистрация в ядре

Прежде чем что-то смонтировать, ядро должно знать, что такая файловая
система вообще существует. Каждая файловая система описывает себя одной
статической структурой `struct file_system_type` и регистрирует её при
загрузке модуля (module) или при старте ядра. Простейший пример —
ramfs, файловая система, которая хранит всё в page cache и никогда не
пишет на диск:

```c
// linux: fs/ramfs/inode.c
static struct file_system_type ramfs_fs_type = {
	.name		= "ramfs",
	.init_fs_context = ramfs_init_fs_context,
	.parameters	= ramfs_fs_parameters,
	.kill_sb	= ramfs_kill_sb,
	.fs_flags	= FS_USERNS_MOUNT,
};

static int __init init_ramfs_fs(void)
{
	return register_filesystem(&ramfs_fs_type);
}
fs_initcall(init_ramfs_fs);
```

- `.name` — имя, которое пользователь пишет в `mount -t ramfs`
  и которое видно в `/proc/filesystems`.
- `.init_fs_context` — функция, с которой начинается каждое монтирование:
  она заводит `struct fs_context`, объект «монтирование в процессе
  подготовки», куда потом складываются параметры (`size=`, `mode=`, имя
  устройства) и из которого в конце получается суперблок. Этот механизм
  называется mount API; мы разберём его в разделе о монтировании.
- `.parameters` — описание допустимых параметров монтирования, по которому
  VFS сама разбирает строку опций.
- `.kill_sb` — функция, которая уничтожает суперблок при последнем
  размонтировании.
- `.fs_flags` — свойства типа. `FS_REQUIRES_DEV` означает, что файловой
  системе нужно блочное устройство (у ext4 он есть, у ramfs нет; отсюда
  пометка `nodev` в `/proc/filesystems`). `FS_USERNS_MOUNT` разрешает
  монтировать эту файловую систему владельцу user namespace без настоящих
  прав root (см. главу 23).

Сама регистрация — добавление структуры в односвязный список:

```c
// linux: fs/filesystems.c
int register_filesystem(struct file_system_type * fs)
{
	int res = 0;
	struct file_system_type ** p;

	if (fs->parameters &&
	    !fs_validate_description(fs->name, fs->parameters))
		return -EINVAL;

	BUG_ON(strchr(fs->name, '.'));
	if (fs->next)
		return -EBUSY;
	write_lock(&file_systems_lock);
	p = find_filesystem(fs->name, strlen(fs->name));
	if (*p)
		res = -EBUSY;
	else
		*p = fs;
	write_unlock(&file_systems_lock);
	return res;
}
```

`find_filesystem()` проходит по списку `file_systems` и возвращает либо
указатель на поле `next` структуры с тем же именем, либо указатель на
`next` последнего элемента. Если имя уже занято — `EBUSY`, иначе новый тип
дописывается в конец. Точка в имени запрещена `BUG_ON`, потому что точкой
отделяется подтип (`fuse.sshfs`: тип `fuse`, подтип `sshfs`). Список
защищён rwlock (`file_systems_lock`): регистрация редкая и берёт
блокировку на запись, а поиск при каждом `mount()` — на чтение
(о rwlock см. главу 12). Именно этот список печатает `/proc/filesystems`.

Тип файловой системы — это ещё не файловая система. Это «класс»: описание
того, как создавать экземпляры. Экземпляр появляется при монтировании и
называется суперблоком.

### Экземпляр: `struct super_block`

Суперблок — объект VFS, описывающий один экземпляр смонтированной
файловой системы. Название пришло из дисковых файловых систем, где
суперблоком называется служебный блок в начале раздела с параметрами всей
файловой системы. VFS-суперблок — его образ в памяти плюс всё, что нужно
ядру для работы с экземпляром; у файловых систем без диска (proc, tmpfs)
VFS-суперблок есть, а дискового нет. Начало структуры:

```c
// linux: include/linux/fs/super_types.h
struct super_block {
	struct list_head			s_list;		/* Keep this first */
	dev_t					s_dev;		/* search index; _not_ kdev_t */
	unsigned char				s_blocksize_bits;
	unsigned long				s_blocksize;
	loff_t					s_maxbytes;	/* Max file size */
	struct file_system_type			*s_type;
	const struct super_operations		*s_op;
	/* ... */
	unsigned long				s_flags;
	unsigned long				s_iflags;	/* internal SB_I_* flags */
	unsigned long				s_magic;
	struct dentry				*s_root;
	struct rw_semaphore			s_umount;
	int					s_count;
	atomic_t				s_active;
	/* ... */
	struct mount				*s_mounts;	/* list of mounts; _not_ for fs use */
	struct block_device			*s_bdev;	/* can go away once we use an accessor for @s_bdev_file */
	/* ... */
	void					*s_fs_info;	/* Filesystem private info */
```

Разберём главные поля.

- `s_list` — звено глобального списка всех суперблоков системы
  (`super_blocks`). По нему, например, `sync()` обходит все файловые
  системы.
- `s_dev` — номер устройства экземпляра. Для дисковой файловой системы это
  номер блочного устройства (`259:2` — раздел NVMe), для файловых систем
  без устройства ядро выдаёт «анонимный» номер с major 0 из пула
  `unnamed_dev_ida` (`0:148`). Именно это число `stat()` возвращает
  в поле `st_dev` у каждого файла: два файла с одинаковым `st_dev` лежат
  в одном экземпляре файловой системы.
- `s_blocksize`, `s_blocksize_bits` — размер блока файловой системы
  (обычно 4096) и его логарифм; `s_maxbytes` — максимальный размер файла.
- `s_type` — обратная ссылка на `file_system_type`; `s_op` — таблица
  `super_operations`.
- `s_flags` — флаги экземпляра: `SB_RDONLY`, `SB_NOSUID`, `SB_NOEXEC`,
  `SB_NOATIME`, `SB_ACTIVE` и другие. Они совпадают по значениям с
  флагами `MS_*` старого вызова `mount(2)`.
- `s_magic` — та самая константа, которую мы видели в `stat -f`.
- `s_root` — dentry корневого каталога экземпляра. С него начинается
  дерево dentry этой файловой системы.
- `s_umount` — rw_semaphore, которая сериализует монтирование,
  перемонтирование и размонтирование экземпляра. `s_count` и `s_active` —
  два счётчика ссылок: первый держит саму структуру в памяти, второй —
  «живость» экземпляра (сколько активных монтирований и внутренних
  пользователей); когда `s_active` падает до нуля, файловая система
  уничтожается через `kill_sb`.
- `s_mounts` — список всех mount, которые показывают этот суперблок.
- `s_bdev` — блочное устройство, если оно есть.
- `s_fs_info` — указатель на частные данные файловой системы
  (`struct ext4_sb_info` у ext4), то самое «наследование» через указатель.

Ниже в структуре лежат `s_inodes` (список всех inode экземпляра),
`s_dentry_lru` и `s_inode_lru` (LRU неиспользуемых dentry и inode — списки,
упорядоченные по давности последнего использования, см. главу 11; к ним
мы вернёмся при разговоре о dcache) и `s_shrink` — shrinker, через который
reclaim (глава 11) сокращает эти кэши.

### Один суперблок, много монтирований

Важное следствие устройства: суперблок и монтирование — разные объекты.
Один и тот же экземпляр файловой системы может быть подключён к дереву
каталогов многократно. В контейнере, где выполняются примеры книги, это
видно прямо: один маленький tmpfs закрывает сразу пять каталогов в
`/proc` и `/sys`, которые контейнеру видеть не положено.

```text
$ awk '$3=="0:148" {print $1, $2, $3, $4, $5, $9}' /proc/self/mountinfo
5824 5925 0:148 / /proc/acpi tmpfs
5825 5925 0:148 / /proc/asound tmpfs
5830 5925 0:148 / /proc/scsi tmpfs
5832 5928 0:148 / /sys/devices/virtual/powercap tmpfs
5833 5928 0:148 / /sys/firmware tmpfs
```

Поля `/proc/self/mountinfo` мы подробно разберём в разделе о
монтировании; здесь важны три: первое — идентификатор mount (у каждой строки
свой), третье — `s_dev` суперблока (у всех строк один и тот же `0:148`),
пятое — точка монтирования. Пять объектов mount, один суперблок.
С дисковыми файловыми системами так же: файлы `/etc/hostname`,
`/etc/hosts` и рабочий каталог примеров подключены в контейнер отдельными
монтированиями, но все лежат на одном разделе:

```text
$ stat -c '%-14n st_dev=%d (%Hd:%Ld)' /etc/hostname /etc/hosts .
/etc/hostname  st_dev=66306 (259:2)
/etc/hosts     st_dev=66306 (259:2)
.              st_dev=66306 (259:2)
```

Как ядро понимает, что для второго монтирования того же раздела не надо
создавать новый суперблок? Это решает функция `get_tree` файловой
системы. Дисковые файловые системы используют общую `get_tree_bdev()`,
которая ищет суперблок по номеру устройства. Вот её рабочая часть из
`get_tree_bdev_flags()`, куда `get_tree_bdev()` передаёт управление:

```c
// linux: fs/super.c
	fc->sb_flags |= SB_NOSEC;
	s = sget_dev(fc, dev);
	if (IS_ERR(s))
		return PTR_ERR(s);

	if (s->s_root) {
		/* Don't summarily change the RO/RW state. */
		if ((fc->sb_flags ^ s->s_flags) & SB_RDONLY) {
			warnf(fc, "%pg: Can't mount, would change RO state", s->s_bdev);
			deactivate_locked_super(s);
			return -EBUSY;
		}
	} else {
		error = setup_bdev_super(s, fc->sb_flags, fc);
		if (!error)
			error = fill_super(s, fc);
		if (error) {
			deactivate_locked_super(s);
			return error;
		}
		s->s_flags |= SB_ACTIVE;
	}

	BUG_ON(fc->root);
	fc->root = dget(s->s_root);
	return 0;
```

`sget_dev()` проходит по суперблокам этого типа (список `fs_supers`
в `file_system_type`) и ищет тот, у которого `s_dev` совпадает с номером
устройства; не найдя, создаёт новый пустой. Признак «суперблок уже
работает» — непустой `s_root`. Если он есть, файловая система не читается
с диска повторно: новое монтирование просто получает ссылку на корень
существующего экземпляра (`fc->root = dget(s->s_root)`). Единственное, что
проверяется, — не пытаемся ли мы смонтировать тот же раздел только для
чтения, когда он уже смонтирован на запись, или наоборот: `SB_RDONLY` —
свойство суперблока, и у одного экземпляра оно одно. Если суперблок новый,
`setup_bdev_super()` открывает устройство, а `fill_super()` — функция
конкретной файловой системы — читает дисковый суперблок, проверяет его
и создаёт корневой inode и dentry.

Файловые системы без устройства (tmpfs, ramfs) используют
`get_tree_nodev()`, которая всегда создаёт новый суперблок с анонимным
номером: каждый `mount -t tmpfs` — отдельная, пустая файловая система
(в 7.0 так же поступает и procfs). sysfs идёт третьим путём: через общий
`sget_fc()` со своей функцией сравнения она ищет существующий экземпляр
для того же network namespace и создаёт новый, только если его нет.

Флаги тоже делятся на два уровня. «Только для чтения» может быть
свойством суперблока (`SB_RDONLY`: экземпляр вообще не пишет на диск) и
свойством отдельного монтирования (`MNT_READONLY`: запись запрещена через
этот mount, но через другой mount того же суперблока возможна). То же
с `nosuid`, `nodev`, `noexec`, `noatime`: в `mountinfo` первые — в конце
строки (опции суперблока), вторые — в шестом поле (опции mount). Это мы
тоже увидим позже.

### `super_operations`

Таблица операций суперблока — это всё, что VFS может попросить у
экземпляра файловой системы в целом:

```c
// linux: include/linux/fs/super_types.h
struct super_operations {
	struct inode *(*alloc_inode)(struct super_block *sb);
	void (*destroy_inode)(struct inode *inode);
	void (*free_inode)(struct inode *inode);
	void (*dirty_inode)(struct inode *inode, int flags);
	int (*write_inode)(struct inode *inode, struct writeback_control *wbc);
	int (*drop_inode)(struct inode *inode);
	void (*evict_inode)(struct inode *inode);
	void (*put_super)(struct super_block *sb);
	int (*sync_fs)(struct super_block *sb, int wait);
	/* ... */
	int (*statfs)(struct dentry *dentry, struct kstatfs *kstatfs);
	void (*umount_begin)(struct super_block *sb);

	int (*show_options)(struct seq_file *seq, struct dentry *dentry);
	/* ... */
};
```

Операции группируются по жизненному циклу inode и экземпляра.

- `alloc_inode` / `destroy_inode` / `free_inode` — выделение и
  освобождение inode вместе с частной частью файловой системы, как мы
  видели на примере ext4. `free_inode` вызывается после RCU grace period
  (см. главу 12): path lookup в режиме RCU может читать inode, который
  в этот момент уже удаляется, и память нельзя отдавать, пока такие
  читатели не закончили.
- `dirty_inode` — уведомление «метаданные inode изменились» (например,
  обновилось время доступа); журналируемые файловые системы здесь
  заносят изменение в журнал.
- `write_inode` — записать inode на диск; его вызывает writeback
  (flusher threads, глава 11).
- `drop_inode` — решение, оставить ли inode в кэше, когда на него не
  осталось ссылок; `evict_inode` — окончательное удаление из памяти, а
  для файла, у которого не осталось имён, — и освобождение места на диске.
- `put_super` — уничтожение экземпляра при размонтировании;
  `sync_fs` — сбросить всё на диск (`sync`, `syncfs()`); `statfs` — ответ
  на `statfs(2)`; `show_options` — печать опций в `/proc/mounts`.

Список в ядре 7.0 длиннее: заморозка (`freeze_fs` для снимков), квоты,
обработка отключения устройства (`remove_bdev`, `shutdown`), сокращение
собственных кэшей файловой системы (`nr_cached_objects`,
`free_cached_objects`). Но центральная тема таблицы видна уже по началу:
суперблок отвечает за то, как inode появляются, записываются и исчезают.

## Inode

### Что хранит inode

Inode (index node) — объект VFS, представляющий один файл как сущность,
независимо от его имён: обычный файл, каталог, символическую ссылку,
файл устройства, FIFO или сокет. У большинства дисковых файловых систем
есть дисковый inode — запись фиксированного формата в таблице inode на
разделе; VFS-inode — его образ в памяти плюс служебные поля ядра.
Файловые системы без дисковых inode (procfs, FAT) создают VFS-inode
«на лету», заполняя поля из того, что у них есть.

Структура большая; разберём её по группам. Сначала то, что нужно для
проверки прав и для path lookup:

```c
// linux: include/linux/fs.h
struct inode {
	umode_t			i_mode;
	unsigned short		i_opflags;
	unsigned int		i_flags;
#ifdef CONFIG_FS_POSIX_ACL
	struct posix_acl	*i_acl;
	struct posix_acl	*i_default_acl;
#endif
	kuid_t			i_uid;
	kgid_t			i_gid;

	const struct inode_operations	*i_op;
	struct super_block	*i_sb;
	struct address_space	*i_mapping;
```

- `i_mode` — тип файла (старшие биты: `S_IFREG`, `S_IFDIR`, `S_IFLNK`,
  `S_IFCHR`, `S_IFBLK`, `S_IFIFO`, `S_IFSOCK`) и права доступа
  (младшие 12 бит: rwx для владельца, группы и остальных плюс setuid,
  setgid, sticky). Это ровно `st_mode` из `stat()`.
- `i_opflags` — кэш свойств, которые иначе пришлось бы вычислять по
  таблице операций: например, флаг `IOP_FASTPERM` говорит, что у inode нет
  своей функции `permission`, и права можно проверять общим кодом без
  косвенного вызова.
- `i_uid`, `i_gid` — владелец и группа во внутреннем представлении ядра
  (`kuid_t`), не зависящем от user namespace; в числа, которые видит
  процесс, они переводятся при каждом `stat()`.
- `i_op` — операции над inode как над объектом каталога: поиск имени,
  создание, удаление, переименование, атрибуты.
- `i_sb` — суперблок, которому принадлежит inode.
- `i_mapping` — указатель на `address_space`, через который идёт page
  cache этого файла (глава 11). Обычно он указывает на `i_data` внутри
  этого же inode. Для файлов блочных устройств кэш принадлежит не inode
  в `/dev`, а самому устройству: при открытии `/dev/sda` указатель
  `f_mapping` открытого файла ставится на `address_space` устройства, и
  все открытия одного диска через разные файлы устройств делят один кэш.

Затем — то, что возвращает `stat()`:

```c
// linux: include/linux/fs.h
	/* Stat data, not accessed from path walking */
	unsigned long		i_ino;
	/* ... */
	union {
		const unsigned int i_nlink;
		unsigned int __i_nlink;
	};
	dev_t			i_rdev;
	loff_t			i_size;
	time64_t		i_atime_sec;
	time64_t		i_mtime_sec;
	time64_t		i_ctime_sec;
	u32			i_atime_nsec;
	u32			i_mtime_nsec;
	u32			i_ctime_nsec;
	u32			i_generation;
	spinlock_t		i_lock;	/* i_blocks, i_bytes, maybe i_size */
	unsigned short          i_bytes;
	u8			i_blkbits;
	enum rw_hint		i_write_hint;
	blkcnt_t		i_blocks;
```

Комментарий в начале группы важен: эти поля не читаются при path lookup,
поэтому лежат отдельно от первой группы, и горячие для поиска данные
помещаются в меньшее число строк кэша. `i_ino` — номер inode, уникальный
в пределах суперблока: пара (`st_dev`, `st_ino`) однозначно определяет
файл в системе. `i_nlink` — число жёстких ссылок, то есть имён в каталогах,
которые ведут на этот inode; оно объявлено `const` внутри объединения,
чтобы файловые системы не меняли его напрямую, а пользовались функциями
`set_nlink()`, `inc_nlink()`, `drop_nlink()`, следящими за согласованностью
счётчиков. `i_rdev` — номер устройства для файлов устройств, `i_size` —
размер в байтах, три пары полей времени — atime, mtime и ctime с
наносекундной точностью, `i_blocks` — сколько 512-байтовых секторов
занято на диске. `i_generation` — «поколение» номера: при повторном
использовании номера inode файловая система его меняет, и NFS по нему
отличает новый файл от удалённого старого с тем же номером.

И наконец, служебная часть:

```c
// linux: include/linux/fs.h
	/* Misc */
	struct inode_state_flags i_state;
	/* 32-bit hole */
	struct rw_semaphore	i_rwsem;
	/* ... */
	struct hlist_node	i_hash;
	/* ... */
	struct list_head	i_lru;		/* inode LRU list */
	struct list_head	i_sb_list;
	struct list_head	i_wb_list;	/* backing dev writeback list */
	union {
		struct hlist_head	i_dentry;
		struct rcu_head		i_rcu;
	};
	atomic64_t		i_version;
	atomic64_t		i_sequence; /* see futex */
	atomic_t		i_count;
	atomic_t		i_dio_count;
	atomic_t		i_writecount;
	/* ... */
	union {
		const struct file_operations	*i_fop;	/* former ->i_op->default_file_ops */
		void (*free_inode)(struct inode *);
	};
	struct file_lock_context	*i_flctx;
	struct address_space	i_data;
	/* ... */
	union {
		struct pipe_inode_info	*i_pipe;
		struct cdev		*i_cdev;
		char			*i_link;
		unsigned		i_dir_seq;
	};
```

- `i_state` — флаги состояния: `I_NEW` (inode только что создан в памяти,
  и файловая система ещё заполняет его с диска), `I_DIRTY_*` (изменён и
  ждёт записи), `I_FREEING` (уничтожается) и другие.
- `i_rwsem` — rw_semaphore inode. Для каталога она защищает его
  содержимое: создание и удаление имён берут её на запись, поиск — на
  чтение. Для обычного файла она сериализует запись и изменение размера.
- `i_hash` — звено в хеш-таблице inode cache, о ней ниже; `i_lru` — звено
  в LRU неиспользуемых inode суперблока; `i_sb_list` — в списке всех inode
  суперблока; `i_wb_list` — в списке inode на writeback.
- `i_dentry` — список всех dentry, ссылающихся на этот inode. Если у файла
  два жёстких имени и оба уже искались, в списке будут два dentry.
- `i_count` — счётчик ссылок на объект inode в памяти; `i_writecount` —
  сколько открытий на запись (отрицательное значение означает запрет записи:
  так ядро не даёт писать в исполняемый файл, который сейчас запущен,
  и `open()` на запись получает `ETXTBSY`).
- `i_fop` — таблица `file_operations`, которую получит каждый `struct file`,
  открытый на этом inode.
- `i_data` — собственный `address_space` файла: xarray страниц page cache
  и операции `a_ops` (глава 11).
- Последнее объединение хранит данные, зависящие от типа: для pipe/FIFO —
  `pipe_inode_info` (глава 13), для символьного устройства — `cdev`
  драйвера, для быстрой символической ссылки — сам текст ссылки (`i_link`),
  для каталогов некоторых файловых систем — счётчик изменений.

Заметим, чего в inode нет: имени и указателя на родительский каталог.
Файл с двумя жёсткими ссылками лежит в двух каталогах сразу, и «главного»
родителя у него нет. Имена — забота dentry.

### Как inode получает свои операции

Таблицы `i_op` и `i_fop` заполняет файловая система, когда создаёт inode
в памяти, и выбирает их по типу файла. Хорошо это видно в ramfs:

```c
// linux: fs/ramfs/inode.c
struct inode *ramfs_get_inode(struct super_block *sb,
				const struct inode *dir, umode_t mode, dev_t dev)
{
	struct inode * inode = new_inode(sb);

	if (inode) {
		inode->i_ino = get_next_ino();
		inode_init_owner(&nop_mnt_idmap, inode, dir, mode);
		inode->i_mapping->a_ops = &ram_aops;
		mapping_set_gfp_mask(inode->i_mapping, GFP_HIGHUSER);
		mapping_set_unevictable(inode->i_mapping);
		simple_inode_init_ts(inode);
		switch (mode & S_IFMT) {
		default:
			init_special_inode(inode, mode, dev);
			break;
		case S_IFREG:
			inode->i_op = &ramfs_file_inode_operations;
			inode->i_fop = &ramfs_file_operations;
			break;
		case S_IFDIR:
			inode->i_op = &ramfs_dir_inode_operations;
			inode->i_fop = &simple_dir_operations;

			/* directory inodes start off with i_nlink == 2 (for "." entry) */
			inc_nlink(inode);
			break;
		case S_IFLNK:
			inode->i_op = &page_symlink_inode_operations;
			inode_nohighmem(inode);
			break;
		}
	}
	return inode;
}
```

- `new_inode(sb)` выделяет inode через `alloc_inode()` и добавляет его
  в список inode суперблока; номер ramfs берёт из общего счётчика
  `get_next_ino()`, потому что диска с таблицей inode у неё нет.
- `inode_init_owner()` ставит владельца (fsuid процесса) и группу
  (от каталога, если у него стоит setgid, иначе fsgid процесса).
- Строки с `i_mapping` настраивают page cache: ramfs хранит данные только
  в нём, поэтому её страницы помечаются unevictable — reclaim не может их
  выбросить, иначе данные пропали бы (глава 11).
- Обычный файл получает операции файла ramfs, каталог — операции каталога
  (`ramfs_dir_inode_operations` с функциями `create`, `mkdir`, `lookup`…)
  и общие `simple_dir_operations` для чтения содержимого. Каталог
  начинает с `i_nlink` = 2: одно имя в родителе плюс запись `.` в самом
  каталоге. Каждый подкаталог добавит ещё одну ссылку своей записью `..`.
- Всё остальное — устройства, FIFO, сокеты — уходит в
  `init_special_inode()`.

Последняя функция показывает, как в VFS устроены файлы устройств:

```c
// linux: fs/inode.c
void init_special_inode(struct inode *inode, umode_t mode, dev_t rdev)
{
	inode->i_mode = mode;
	switch (inode->i_mode & S_IFMT) {
	case S_IFCHR:
		inode->i_fop = &def_chr_fops;
		inode->i_rdev = rdev;
		break;
	case S_IFBLK:
		if (IS_ENABLED(CONFIG_BLOCK))
			inode->i_fop = &def_blk_fops;
		inode->i_rdev = rdev;
		break;
	case S_IFIFO:
		inode->i_fop = &pipefifo_fops;
		break;
	case S_IFSOCK:
		/* leave it no_open_fops */
		break;
	/* ... */
	}
}
```

Файл устройства на любой файловой системе — просто inode с типом
`S_IFCHR` или `S_IFBLK` и номером устройства в `i_rdev`. Его `i_fop` —
не операции драйвера, а общая заглушка: `def_chr_fops` для символьных
устройств, `def_blk_fops` для блочных. Драйвер подключается только при
открытии: функция `open` из `def_chr_fops` (`chrdev_open()`) по `i_rdev`
находит зарегистрированный драйвером `struct cdev` и подменяет таблицу
операций открытого файла на таблицу драйвера. Поэтому `/dev/null` можно
создать на любой файловой системе командой `mknod`, и он будет работать —
файловой системе ничего не нужно знать о драйвере. FIFO получает
`pipefifo_fops`, и при открытии становится pipe (глава 13). Сокет вообще
нельзя открыть через `open()`: у него остаётся таблица `no_open_fops`,
и подключаются к нему через `connect()`.

### Inode cache

Дисковой файловой системе прочитать inode с диска дорого, а один и тот же
файл открывают часто. Кроме того, у каждого файла в памяти должен быть
ровно один VFS-inode: если два процесса откроют один файл и получат два
разных объекта, их блокировки, page cache и счётчики разойдутся. Обе
задачи решает inode cache — глобальная хеш-таблица `inode_hashtable`,
в которой inode ищутся по паре (суперблок, номер). Файловые системы
обращаются к ней через `iget_locked()`:

```c
// linux: fs/inode.c
struct inode *iget_locked(struct super_block *sb, unsigned long ino)
{
	struct hlist_head *head = inode_hashtable + hash(sb, ino);
	struct inode *inode;
	bool isnew;

	might_sleep();

again:
	inode = find_inode_fast(sb, head, ino, false, &isnew);
	if (inode) {
		if (IS_ERR(inode))
			return NULL;
		if (unlikely(isnew))
			wait_on_new_inode(inode);
		if (unlikely(inode_unhashed(inode))) {
			iput(inode);
			goto again;
		}
		return inode;
	}

	inode = alloc_inode(sb);
	if (inode) {
		struct inode *old;

		spin_lock(&inode_hash_lock);
		/* We released the lock, so.. */
		old = find_inode_fast(sb, head, ino, true, &isnew);
		if (!old) {
			inode->i_ino = ino;
			spin_lock(&inode->i_lock);
			inode_state_assign(inode, I_NEW);
			hlist_add_head_rcu(&inode->i_hash, head);
			spin_unlock(&inode->i_lock);
			spin_unlock(&inode_hash_lock);
			inode_sb_list_add(inode);

			/* Return the locked inode with I_NEW set, the
			 * caller is responsible for filling in the contents
			 */
```

Логика функции — классический кэш с защитой от гонки.

1. `hash(sb, ino)` смешивает адрес суперблока с номером inode: одинаковые
   номера в разных файловых системах попадают в разные цепочки.
2. `find_inode_fast()` ищет inode в цепочке. Если нашёлся — берётся ссылка
   (`i_count` увеличивается), и это попадание в кэш. Если найденный inode
   ещё в состоянии `I_NEW` — кто-то другой прямо сейчас читает его с диска —
   функция ждёт окончания чтения, а не читает второй раз.
3. Если не нашёлся — выделяется новый inode. Выделение может спать, поэтому
   делается без `inode_hash_lock`, а после взятия блокировки поиск
   повторяется: пока мы выделяли память, другой поток (thread) мог вставить тот же
   inode.
4. Если гонки не было, inode вставляется в цепочку с флагом `I_NEW` и
   возвращается вызывающему. Файловая система видит `I_NEW` и понимает,
   что должна заполнить inode с диска, а потом вызвать `unlock_new_inode()`,
   который снимет флаг и разбудит ждущих.

Так ext4 в `ext4_iget()` получает inode по номеру из записи каталога:
сначала `iget_locked()`, и если inode оказался новым — чтение дискового
inode, разбор полей, выбор таблиц операций по типу, как в ramfs.

Сколько inode сейчас в памяти и сколько из них не используется, ядро
показывает в `/proc/sys/fs/inode-nr`:

```text
$ cat /proc/sys/fs/inode-nr
384288	94008
```

Первое число — все VFS-inode в памяти, второе — неиспользуемые: те, на
которые нет ни одной ссылки, но которые оставлены в кэше на случай
повторного обращения.

### Счётчики `i_count` и `i_nlink`

У inode два счётчика, и их легко спутать. `i_nlink` — сколько у файла имён
на диске; `i_count` — сколько ссылок на объект в памяти держит ядро:
dentry, открытые файлы (через dentry), временные ссылки во время операций.
Файл удаляется с диска только тогда, когда обнулились оба: имён больше
нет, и в памяти им никто не пользуется. Решение принимается в момент,
когда отпускается последняя ссылка в памяти:

```c
// linux: fs/inode.c
static void iput_final(struct inode *inode)
{
	struct super_block *sb = inode->i_sb;
	const struct super_operations *op = inode->i_sb->s_op;
	int drop;

	WARN_ON(inode_state_read(inode) & I_NEW);
	VFS_BUG_ON_INODE(atomic_read(&inode->i_count) != 0, inode);

	if (op->drop_inode)
		drop = op->drop_inode(inode);
	else
		drop = inode_generic_drop(inode);

	if (!drop &&
	    !(inode_state_read(inode) & I_DONTCACHE) &&
	    (sb->s_flags & SB_ACTIVE)) {
		__inode_lru_list_add(inode, true);
		spin_unlock(&inode->i_lock);
		return;
	}
	/* ... */
	inode_lru_list_del(inode);
	spin_unlock(&inode->i_lock);

	evict(inode);
}
```

```c
// linux: include/linux/fs.h
static inline int inode_generic_drop(struct inode *inode)
{
	return !inode->i_nlink || inode_unhashed(inode);
}
```

`iput_final()` вызывается из `iput()`, когда `i_count` дошёл до нуля.
Файловая система решает через `drop_inode` (или общее правило
`inode_generic_drop()`), нужен ли inode дальше. Общее правило простое:
если имён не осталось (`i_nlink` == 0) или inode уже убран из хеш-таблицы,
держать его незачем. Иначе inode кладётся в LRU суперблока и остаётся
в памяти без ссылок — это и есть «неиспользуемые» inode из
`inode-nr`. Если же решено удалять, `evict()` вызывает
`super_operations->evict_inode`, и для файла без имён файловая система
освобождает его блоки данных и сам дисковый inode.

Из этого следует знаменитое свойство UNIX: удалить открытый файл можно,
и он продолжит работать. `unlink()` убирает имя (dentry) и уменьшает
`i_nlink`, но открытый файл держит ссылку на dentry, а dentry — на inode,
поэтому `i_count` не равен нулю, и `iput_final()` не вызывается. Данные
исчезнут с диска только при последнем `close()`. Проверим это программой
`names.c`:

```c
{{#include ../../examples/14-vfs/names.c:main}}
```

```text
$ make build/names
$ build/names
1. two names, one inode
  stat(a): ino=7211025 nlink=2 size=6
  stat(b): ino=7211025 nlink=2 size=6
2. remove both names while the file is open
  fd 3 -> "a (deleted)" ino=7211025 nlink=0
  read() still works: 6 bytes "hello"
  linkat() to bring it back: No such file or directory
3. O_TMPFILE: an inode that never had a name
  fd 3 -> "#7211025 (deleted)" ino=7211025 nlink=0
  linkat() gave it a name:
  stat(d): ino=7211025 nlink=1 size=4
  fd 3 -> "#7211025 (deleted)" ino=7211025 nlink=1
4. rename keeps the open file, the fd follows the new name
  fd 3 -> "e" ino=7211025 nlink=1
```

Разберём каждый шаг.

1. `link("a", "b")` создаёт второе имя: в каталоге появилась вторая запись
   с тем же номером inode, и `i_nlink` стал равен 2. Оба имени
   равноправны; «оригинала» нет.
2. После удаления обоих имён `fstat()` по открытому descriptor
   показывает `nlink=0`, а чтение по-прежнему возвращает данные. Ссылка
   `/proc/self/fd/3` строится из dentry, через который файл был открыт;
   этот dentry больше не в хеш-таблице dcache (unhashed), и функция
   `d_path()` дописывает к имени ` (deleted)`. Попытка вернуть файлу имя
   через `linkat()` проваливается с `ENOENT`: `vfs_link()` прямо запрещает
   создавать ссылку на inode с `i_nlink` == 0, иначе файл, чьё удаление
   уже было «обещано» файловой системе, ожил бы.
3. `O_TMPFILE` создаёт inode в указанном каталоге, но без имени, сразу
   с `i_nlink` == 0. Такой inode помечается `I_LINKABLE`, и для него
   `linkat()` разрешён: это способ атомарно создать полностью записанный
   файл и только потом показать его под именем. Dentry открытого файла
   называется `#<номер inode>` — так его именует `d_mark_tmpfile()`.
   После `linkat()` у inode появилось имя `d` и `nlink=1`, но открытый
   файл по-прежнему ссылается на свой безымянный dentry, поэтому
   `/proc/self/fd/3` всё ещё показывает `(deleted)`. Имя принадлежит
   dentry, а не inode, и новое имя — это новый dentry.
   Заметим и то, что ext4 выдала временному файлу тот же номер inode,
   что был у удалённого на шаге 2: тот inode освободился при `close()`.
4. После `rename()` открытый файл указывает на тот же dentry, а
   `rename()` переместил этот dentry под новое имя (`d_move()`), поэтому
   `/proc/self/fd/3` сразу показывает `e`.

Этим объясняется и практическое наблюдение: если удалить большой
лог-файл, в который пишет работающий демон, место на диске не
освободится, пока демон не закроет файл. `df` покажет занятое место,
`du` его не найдёт, а `ls -l /proc/<pid>/fd | grep deleted` покажет виновника.

## Dentry и dcache

### Зачем имени отдельный объект

Чтобы открыть `/usr/lib/x86_64-linux-gnu/libc.so.6`, нужно найти в корневом
каталоге имя `usr`, в нём — `lib`, затем `x86_64-linux-gnu` и наконец
`libc.so.6`. Каждый шаг — поиск имени в каталоге, а каталог на диске —
это файл со списком записей «имя → номер inode», который надо прочитать
и разобрать. Если делать это при каждом `open()`, система утонула бы
в чтении каталогов: через путь `/usr/lib` проходит почти каждый запуск
программы.

Поэтому результат каждого поиска имени запоминается в объекте dentry
(directory entry). Dentry связывает три вещи: родительский каталог (его
dentry), имя-строку и inode, на который это имя указывает. Все dentry
вместе образуют dcache — кэш имён в памяти, который повторяет ту часть
дерева каталогов, к которой недавно обращались. Path lookup почти всегда
находит каждый компонент пути в dcache и до файловой системы не доходит
вообще.

Dentry — не копия дисковой записи каталога. Это объект VFS, и у файловых
систем, где каталоги не хранятся на диске (procfs, sysfs), dentry
создаются при поиске точно так же. Для tmpfs и ramfs dcache — это и есть
единственное хранилище структуры каталогов: каталог tmpfs — это просто
его dentry с детьми, закреплёнными в памяти.

### `struct dentry`

```c
// linux: include/linux/dcache.h
struct dentry {
	/* RCU lookup touched fields */
	unsigned int d_flags;		/* protected by d_lock */
	seqcount_spinlock_t d_seq;	/* per dentry seqlock */
	struct hlist_bl_node d_hash;	/* lookup hash list */
	struct dentry *d_parent;	/* parent directory */
	union {
	struct qstr __d_name;		/* for use ONLY in fs/dcache.c */
	const struct qstr d_name;
	};
	struct inode *d_inode;		/* Where the name belongs to - NULL is
					 * negative */
	union shortname_store d_shortname;
	/* --- cacheline 1 boundary (64 bytes) was 32 bytes ago --- */

	/* Ref lookup also touches following */
	const struct dentry_operations *d_op;
	struct super_block *d_sb;	/* The root of the dentry tree */
	unsigned long d_time;		/* used by d_revalidate */
	void *d_fsdata;			/* fs-specific data */
	/* --- cacheline 2 boundary (128 bytes) --- */
	struct lockref d_lockref;	/* per-dentry lock and refcount
					 * keep separate from RCU lookup area if
					 * possible!
					 */

	union {
		struct list_head d_lru;		/* LRU list */
		wait_queue_head_t *d_wait;	/* in-lookup ones only */
	};
	struct hlist_node d_sib;	/* child of parent list */
	struct hlist_head d_children;	/* our children */
	/*
	 * d_alias and d_rcu can share memory
	 */
	union {
		struct hlist_node d_alias;	/* inode alias list */
		struct hlist_bl_node d_in_lookup_hash;	/* only for in-lookup ones */
	 	struct rcu_head d_rcu;
	} d_u;
};
```

Структура разделена комментариями на зоны по тому, кто к ним обращается,
и это прямо отражает устройство path lookup.

Первая зона — поля, которые читает быстрый поиск без блокировок
(RCU-walk):

- `d_flags` — флаги: тип объекта, на который указывает имя
  (`DCACHE_DIRECTORY_TYPE`, `DCACHE_REGULAR_TYPE`, `DCACHE_SYMLINK_TYPE`,
  отсутствие inode), `DCACHE_MOUNTED` (на этот каталог что-то смонтировано),
  флаги наличия операций `d_op` и состояния в кэше. Тип продублирован здесь
  из inode, чтобы поиск не заходил в inode ради вопроса «это каталог?».
- `d_seq` — счётчик последовательности (seqcount, см. главу 12). Он
  увеличивается, когда у dentry меняются имя или родитель (`rename()`),
  когда он получает или теряет inode (создание файла, `unlink()`) и когда
  его убирают из хеш-таблицы. Поиск без блокировок проверяет по нему, что
  прочитанное им состояние не было «порвано» параллельным изменением.
- `d_hash` — звено в цепочке хеш-таблицы dcache.
- `d_parent` — dentry родительского каталога. У корня файловой системы
  `d_parent` указывает на сам dentry.
- `d_name` — имя: `struct qstr` из указателя на строку, длины и хеша.
  Короткие имена (до 39 символов на 64-битных системах, `DNAME_INLINE_LEN`
  = 40 байтов вместе с нулевым) хранятся прямо в `d_shortname` внутри
  dentry, длинные — в отдельно выделенной строке.
- `d_inode` — inode, на который указывает имя, или `NULL`: тогда это
  negative dentry, запомненное отсутствие имени.

Вторая зона читается при поиске со ссылками (REF-walk): таблица `d_op`,
суперблок `d_sb`, данные для перепроверки `d_time` и частные данные
файловой системы `d_fsdata`.

Третья зона — изменяемая: `d_lockref` объединяет spinlock `d_lock`
и счётчик ссылок в одно 64-битное слово (`struct lockref`), чтобы
увеличивать счётчик одной атомарной операцией cmpxchg без взятия
блокировки, пока блокировку никто не держит. Комментарий просит держать её
подальше от первой зоны: каждое изменение счётчика инвалидирует строку
кэша на других CPU, и если бы в той же строке лежали поля для RCU-walk,
поиск на всех процессорах (CPU) платил бы за чужие `dget()`.

Остальное — связи: `d_lru` — место в LRU неиспользуемых dentry
суперблока, `d_sib` и `d_children` — список детей каталога (по нему,
например, обходится поддерево при размонтировании), `d_alias` — звено
в списке `i_dentry` inode, то есть в списке всех имён одного файла.

Размер `struct dentry` на x86-64 — ровно 192 байта, три строки кэша;
это видно по комментариям с границами строк и по выбору
`DNAME_INLINE_WORDS`. Dentry выделяются из своего slab-кэша
`dentry` (см. главу 10).

### Хеш-таблица dcache

Дерево dentry связано указателями `d_parent` и списками детей, но искать
по нему перебором детей было бы медленно: в каталоге могут быть сотни
тысяч имён. Поэтому все dentry, кроме удалённых, лежат ещё и в одной
глобальной хеш-таблице `dentry_hashtable`. Ключ — пара (родитель, имя),
а хеш вычисляется так, что родитель входит в него: функция `hash_name()`
в `fs/namei.c` в качестве начального значения берёт адрес dentry
родительского каталога (`y = (unsigned long)nd->path.dentry`). Одно и то
же имя `lib` в каталогах `/usr` и `/` даёт разные хеши и обычно попадает
в разные цепочки.

Размер таблицы выбирается при загрузке пропорционально памяти: на машине
с десятками гигабайтов это миллионы цепочек. Указатель на таблицу и сдвиг
для индекса — константы времени выполнения: ядро после загрузки
вписывает их прямо в машинный код функции `d_hash()`, чтобы не читать
лишний раз переменные из памяти:

```c
// linux: fs/dcache.c
static inline struct hlist_bl_head *d_hash(unsigned long hashlen)
{
	return runtime_const_ptr(dentry_hashtable) +
		runtime_const_shift_right_32(hashlen, d_hash_shift);
}
```

Поиск по таблице без блокировок выглядит так:

```c
// linux: fs/dcache.c
struct dentry *__d_lookup_rcu(const struct dentry *parent,
				const struct qstr *name,
				unsigned *seqp)
{
	u64 hashlen = name->hash_len;
	const unsigned char *str = name->name;
	struct hlist_bl_head *b = d_hash(hashlen);
	struct hlist_bl_node *node;
	struct dentry *dentry;
	/* ... */
	hlist_bl_for_each_entry_rcu(dentry, node, b, d_hash) {
		unsigned seq;
		/* ... */
		seq = raw_seqcount_begin(&dentry->d_seq);
		if (dentry->d_parent != parent)
			continue;
		if (dentry->d_name.hash_len != hashlen)
			continue;
		if (unlikely(dentry_cmp(dentry, str, hashlen_len(hashlen)) != 0))
			continue;
		/* ... */
		if (unlikely(d_unhashed(dentry)))
			continue;
		*seqp = seq;
		return dentry;
	}
	return NULL;
}
```

1. `name->hash_len` — 64-битное слово, где хеш имени и его длина
   упакованы вместе (их заранее посчитал `hash_name()`). По нему
   выбирается цепочка.
2. Цепочка обходится под защитой RCU: элементы могут удаляться
   параллельно, но память освобождённого dentry не будет переиспользована,
   пока мы находимся в RCU read-side critical section.
3. Для каждого кандидата сначала запоминается его `d_seq`. Затем дешёвые
   проверки: тот ли родитель, совпадают ли хеш и длина (одно сравнение
   64-битных слов). Только если всё совпало, сравниваются сами строки
   (`dentry_cmp()` тоже сравнивает по машинному слову, а не по байту).
4. Найденный dentry возвращается вместе со значением `d_seq`. Сама
   функция не гарантирует, что dentry не переименовали в процессе:
   это обязан проверить вызывающий, сравнив запомненный `seq` с текущим.
   В этом суть RCU-walk: читать всё без блокировок, а потом проверять,
   что прочитанное согласовано.

Ни одной блокировки и ни одной записи в общую память: поиск компонента
пути в dcache на многопроцессорной машине масштабируется линейно,
сколько бы процессоров ни искали одновременно.

### Negative dentry

Если имени в каталоге нет, dentry, который VFS выделила для поиска, не
выбрасывается: он остаётся в dcache с `d_inode` = `NULL`. Такой negative dentry запоминает отрицательный
ответ, и повторный поиск того же отсутствующего имени тоже решается
в dcache. Это важнее, чем кажется. Динамический загрузчик при запуске
программы ищет каждую библиотеку по списку каталогов, и в большинстве
из них её нет; компилятор ищет заголовки по десятку путей `-I`; командная
оболочка ищет команды по `PATH`. Без negative dentry каждая такая
неудачная проверка шла бы в файловую систему.

В функции `lookup` каталога файловая система делает negative dentry
естественным образом. ramfs, где все существующие имена уже есть
в dcache, на любой промах отвечает «нет такого»:

```c
// linux: fs/libfs.c
struct dentry *simple_lookup(struct inode *dir, struct dentry *dentry, unsigned int flags)
{
	if (dentry->d_name.len > NAME_MAX)
		return ERR_PTR(-ENAMETOOLONG);
	if (!dentry->d_op && !(dentry->d_flags & DCACHE_DONTCACHE)) {
		spin_lock(&dentry->d_lock);
		dentry->d_flags |= DCACHE_DONTCACHE;
		spin_unlock(&dentry->d_lock);
	}
	if (IS_ENABLED(CONFIG_UNICODE) && IS_CASEFOLDED(dir))
		return NULL;

	d_add(dentry, NULL);
	return NULL;
}
```

VFS передаёт в `lookup` уже выделенный dentry с именем; `d_add(dentry, NULL)`
вставляет его в хеш-таблицу без inode. Флаг `DCACHE_DONTCACHE` говорит,
что после использования такой dentry держать не нужно: в файловой системе
в памяти промах стоит дёшево. Дисковые файловые системы поступают иначе:
`ext4_lookup()` ищет имя в каталоге на диске, при успехе получает inode
через `ext4_iget()` (то есть через inode cache), а в конце вызывает
`d_splice_alias(inode, dentry)`, который при `inode` = `NULL` тоже
делает dentry negative — и такой dentry остаётся в кэше.

Посмотрим, как negative dentry накапливаются. Программа `negdent.c`
выполняет `stat()` для 100 000 несуществующих имён дважды и печатает
счётчики dcache из `/proc/sys/fs/dentry-state`:

```c
{{#include ../../examples/14-vfs/negdent.c:main}}
```

```text
$ build/negdent
lookups of missing names: 100000
nr_dentry     817774 ->   917774  (+100000)
nr_unused     688494 ->   788494  (+100000)
nr_negative   468800 ->   568800  (+100000)
first pass  1746 ns per stat()
second pass 624 ns per stat()
```

Каждый неудачный `stat()` оставил в памяти ровно один dentry: общее число
выросло на 100 000, все они не используются (`nr_unused`) и все negative.
Первые четыре поля файла — `nr_dentry`, `nr_unused`, `age_limit`,
`want_pages`, пятое — `nr_negative`; программа читает их по порядку.
Второй проход почти втрое быстрее первого: на этот раз ответ «нет такого
файла» дал dcache, и ext4 не пришлось искать имя в индексе каталога.
Оставшиеся 600 нс — это сам системный вызов, форматирование имени
и проход по пути в RCU-walk.

На этом же примере видна и обратная сторона: negative dentry ничто не
ограничивает, кроме давления на память. Программа, которая в цикле
проверяет случайные имена, может набить dcache миллионами отрицательных
записей. Они не опасны — их выбросит reclaim, — но занимают память и
удлиняют цепочки хеш-таблицы. Для `unlink()` существует настройка
`/proc/sys/fs/dentry-negative`: при значении 1 удаление файла сразу
выбрасывает dentry, а не превращает его в negative. По умолчанию она
выключена, и функция `d_delete()` поступает так:

```c
// linux: fs/dcache.c
void d_delete(struct dentry * dentry)
{
	struct inode *inode = dentry->d_inode;

	spin_lock(&inode->i_lock);
	spin_lock(&dentry->d_lock);
	/*
	 * Are we the only user?
	 */
	if (dentry->d_lockref.count == 1) {
		if (dentry_negative_policy)
			__d_drop(dentry);
		dentry->d_flags &= ~DCACHE_CANT_MOUNT;
		dentry_unlink_inode(dentry);
	} else {
		__d_drop(dentry);
		spin_unlock(&dentry->d_lock);
		spin_unlock(&inode->i_lock);
	}
}
```

Если удаляемым именем больше никто не пользуется (единственная ссылка —
у самого `unlink()`), dentry отвязывается от inode
(`dentry_unlink_inode()`) и остаётся в хеш-таблице как negative: следующий
`open(O_CREAT)` того же имени сразу найдёт его и превратит обратно
в положительный. Если же dentry кто-то держит — например, файл открыт,
как в программе `names.c`, — его нельзя сделать negative, ведь открытый
файл по-прежнему ссылается через него на inode. Тогда `__d_drop()` просто
убирает его из хеш-таблицы: имя больше не находится поиском, а dentry
доживает, пока его держат. Именно такой «выброшенный из хеша» dentry
`d_path()` и помечает как ` (deleted)`.

### Счётчик ссылок, LRU и shrinker

Каждый, кто пользуется dentry дольше одного RCU-прохода, держит на него
ссылку в `d_lockref.count`: открытый файл, текущий каталог процесса,
точка монтирования, ребёнок (каждый dentry держит ссылку на своего
родителя, поэтому каталог не исчезнет из кэша, пока в кэше есть хоть
один его потомок). Ссылки берутся функцией `dget()` и отпускаются `dput()`.

Когда `dput()` отпускает последнюю ссылку, dentry не уничтожается:
он остаётся в хеш-таблице, а функция `retain_dentry()` решает, оставить
ли его в кэше:

```c
// linux: fs/dcache.c
static inline bool retain_dentry(struct dentry *dentry, bool locked)
{
	unsigned int d_flags;

	smp_rmb();
	d_flags = READ_ONCE(dentry->d_flags);

	// Unreachable? Nobody would be able to look it up, no point retaining
	if (unlikely(d_unhashed(dentry)))
		return false;

	// Same if it's disconnected
	if (unlikely(d_flags & DCACHE_DISCONNECTED))
		return false;

	// ->d_delete() might tell us not to bother, but that requires
	// ->d_lock; can't decide without it
	if (unlikely(d_flags & DCACHE_OP_DELETE)) {
		if (!locked || dentry->d_op->d_delete(dentry))
			return false;
	}

	// Explicitly told not to bother
	if (unlikely(d_flags & DCACHE_DONTCACHE))
		return false;
	/* ... */
	if (unlikely(!(d_flags & DCACHE_LRU_LIST))) {
		if (!locked)
			return false;
		d_lru_add(dentry);
	} else if (unlikely(!(d_flags & DCACHE_REFERENCED))) {
		if (!locked)
			return false;
		dentry->d_flags |= DCACHE_REFERENCED;
	}
	return true;
}
```

Не держим dentry, который уже недоступен поиском (unhashed, как у
удалённого открытого файла), «отсоединённый» от дерева, dentry, про
который файловая система сказала `d_delete` → «не кэшировать», и dentry
с `DCACHE_DONTCACHE`. Все остальные попадают в LRU-список своего
суперблока (`s_dentry_lru`), а если уже были там — получают отметку
`DCACHE_REFERENCED`: «к нему обращались, пока он лежал в LRU». Параметр
`locked` отражает оптимизацию: быстрый путь `dput()` пытается обойтись
без `d_lock`, и если для решения нужна блокировка (надо изменить флаги
или список), функция возвращает `false`, а `dput()` повторяет попытку
с блокировкой.

Неиспользуемые dentry и inode лежат в памяти, пока её хватает. Когда
памяти не хватает, reclaim (глава 11) вызывает shrinkers — функции
сокращения кэшей ядра. У каждого суперблока есть свой shrinker
(`s_shrink`), и его функция `super_cache_scan()` распределяет заданное
число объектов для освобождения пропорционально между dentry, inode и
частными кэшами файловой системы, сокращая сначала dcache: пока dentry
жив, он держит ссылку на inode, и inode освободить нельзя. При обходе LRU
dentry с отметкой `DCACHE_REFERENCED` получают второй шанс: отметка
снимается, а сам dentry переносится в конец списка (`LRU_ROTATE`).
Освобождаются те, к кому с прошлого прохода не обращались.
Агрессивность этого сокращения относительно page cache задаёт
`/proc/sys/vm/vfs_cache_pressure` (100 по умолчанию; больше — кэши
имён и inode сокращаются охотнее).

## Открытый файл: `struct file`

### Поля

Inode описывает файл, dentry — имя, а `struct file` — один акт открытия:
то, что получилось в результате конкретного вызова `open()`, `socket()`,
`pipe()` или `memfd_create()`. Два вызова `open()` одного и того же файла
дают две разные `struct file` с общим dentry и inode, но со своей
позицией и своими флагами.

```c
// linux: include/linux/fs.h
struct file {
	spinlock_t			f_lock;
	fmode_t				f_mode;
	const struct file_operations	*f_op;
	struct address_space		*f_mapping;
	void				*private_data;
	struct inode			*f_inode;
	unsigned int			f_flags;
	unsigned int			f_iocb_flags;
	const struct cred		*f_cred;
	struct fown_struct		*f_owner;
	/* --- cacheline 1 boundary (64 bytes) --- */
	union {
		const struct path	f_path;
		struct path		__f_path;
	};
	union {
		/* regular files (with FMODE_ATOMIC_POS) and directories */
		struct mutex		f_pos_lock;
		/* pipes */
		u64			f_pipe;
	};
	loff_t				f_pos;
#ifdef CONFIG_SECURITY
	void				*f_security;
#endif
	/* --- cacheline 2 boundary (128 bytes) --- */
	errseq_t			f_wb_err;
	errseq_t			f_sb_err;
#ifdef CONFIG_EPOLL
	struct hlist_head		*f_ep;
#endif
	union {
		struct callback_head	f_task_work;
		struct llist_node	f_llist;
		struct file_ra_state	f_ra;
		freeptr_t		f_freeptr;
	};
	file_ref_t			f_ref;
	/* --- cacheline 3 boundary (192 bytes) --- */
} __randomize_layout
```

- `f_mode` — внутренний режим открытого файла, флаги `FMODE_*`: можно ли
  читать (`FMODE_READ`), писать (`FMODE_WRITE`), позиционироваться
  (`FMODE_LSEEK`), делать `pread`/`pwrite` (`FMODE_PREAD`, `FMODE_PWRITE`);
  есть ли у файловой системы функции чтения и записи (`FMODE_CAN_READ`,
  `FMODE_CAN_WRITE`); нужна ли блокировка позиции (`FMODE_ATOMIC_POS`);
  является ли файл потоком без позиции (`FMODE_STREAM`); открыт ли он
  только как ссылка на место в дереве (`FMODE_PATH`). Эти флаги вычисляет
  ядро при открытии, и дальше все проверки идут по ним, а не по флагам
  пользователя.
- `f_op` — таблица `file_operations`, скопированная из `inode->i_fop`
  при открытии (и, возможно, подменённая, как у символьных устройств).
- `f_mapping` — `address_space` для page cache, обычно равен
  `inode->i_mapping`.
- `private_data` — частные данные драйвера или файловой системы. У pipe
  здесь `pipe_inode_info`, у сокета — `struct socket`, у eventfd —
  его контекст (глава 13).
- `f_inode` — inode, кэшированный прямо в файле, чтобы не ходить через
  dentry.
- `f_flags` — флаги, переданные в `open()`: `O_APPEND`, `O_NONBLOCK`,
  `O_DIRECT`, `O_SYNC` и режим доступа. Их можно прочитать через
  `fcntl(F_GETFL)` и частично изменить через `F_SETFL`.
- `f_cred` — учётные данные (credentials) процесса в момент открытия.
  Права на сами `read()` и `write()` проверяются один раз, при открытии,
  и дальше определяются `f_mode`. Но некоторые операции позже сверяются
  именно с `f_cred`, а не с правами текущего процесса: например, запись
  в `/proc/PID/uid_map` проверяет capability функцией `file_ns_capable()`
  по `f_cred`, а `/proc/kallsyms` по `f_cred` решает, показывать ли
  настоящие адреса.
  Это закрывает приём, при котором непривилегированный процесс открывает
  такой файл и подсовывает descriptor привилегированной программе
  (скажем, как её stdout), чтобы та записала в него от своего имени.
- `f_path` — пара (mount, dentry): где в дереве находится файл. Именно из
  неё строится ссылка в `/proc/PID/fd`.
- `f_pos` и `f_pos_lock` — текущая позиция и mutex, который её защищает.
  Позиция — свойство `struct file`, а не inode и не descriptor; отсюда
  все эффекты с общими позициями, которые мы увидим ниже.
- `f_wb_err`, `f_sb_err` — снимки счётчиков ошибок writeback (`errseq_t`)
  на момент открытия. Через них `fsync()` сообщает каждому открытому файлу
  об ошибке записи на диск ровно один раз, даже если ошибка случилась,
  когда writeback выполнял чужие данные (глава 11).
- `f_ra` — состояние readahead этого открытия (глава 11).
- `f_ref` — счётчик ссылок на `struct file`.

`struct file` занимает 184 байта; выделяется она из slab-кэша
`filp` (с `SLAB_HWCACHE_ALIGN`, поэтому объект в нём выровнен до тех же
трёх строк кэша, 192 байт) функцией `alloc_empty_file()`, которая заодно следит за общесистемным
пределом числа открытых файлов. Текущее число и предел видны в
`/proc/sys/fs/file-nr`:

```text
$ cat /proc/sys/fs/file-nr
7512	0	9223372036854775807
```

Первое число — сколько `struct file` выделено сейчас во всей системе,
второе всегда 0 (раньше там было число свободных структур), третье —
`file-max`. При превышении предела `open()` получает `ENFILE`
(в отличие от `EMFILE` — исчерпания таблицы одного процесса), а процессы
с `CAP_SYS_ADMIN` могут превысить его. Ubuntu выставляет предел в максимум
`long`, то есть фактически отключает: число файлов ограничивают лимиты
процессов и память.

### Счётчик ссылок и отложенное закрытие

`struct file` живёт, пока на неё есть ссылки, а ссылки держат: ячейки
таблиц descriptor (после `dup()` и `fork()` их может быть несколько),
сообщения `SCM_RIGHTS` в очередях сокетов, отображения `mmap()` (каждая VMA — описание
отображённой области адресного пространства, глава 9, — держит ссылку
на файл, поэтому файл можно закрыть сразу после `mmap()`),
`epoll` и временные ссылки, которые берёт сам системный вызов на время
работы. Когда последняя ссылка отпущена, вызывается `fput()`:

```c
// linux: fs/file_table.c
static void __fput_deferred(struct file *file)
{
	struct task_struct *task = current;

	if (unlikely(!(file->f_mode & (FMODE_BACKING | FMODE_OPENED)))) {
		file_free(file);
		return;
	}

	if (likely(!in_interrupt() && !(task->flags & PF_KTHREAD))) {
		init_task_work(&file->f_task_work, ____fput);
		if (!task_work_add(task, &file->f_task_work, TWA_RESUME))
			return;
		/*
		 * After this task has run exit_task_work(),
		 * task_work_add() will fail.  Fall through to delayed
		 * fput to avoid leaking *file.
		 */
	}

	if (llist_add(&file->f_llist, &delayed_fput_list))
		schedule_delayed_work(&delayed_fput_work, 1);
}

void fput(struct file *file)
{
	if (unlikely(file_ref_put(&file->f_ref)))
		__fput_deferred(file);
}
```

Закрытие файла откладывается. `fput()`, уменьшив счётчик до нуля, не
закрывает файл сразу, а ставит задание в task work — список функций,
которые ядро выполнит, когда этот поток будет возвращаться в user space
(мы встречали этот механизм в главе 3, в работе перед возвратом из
системного вызова). Причина — в том, что последний `fput()` может
случиться где угодно: глубоко внутри другой операции, под блокировками,
в контексте, где спать нельзя, а закрытие файла может спать долго
(сетевая файловая система сбрасывает данные на сервер, драйвер ждёт
устройство). Если вызов произошёл в прерывании (interrupt) или в потоке
ядра, у которого нет возврата в user space, файл кладётся в общий список
`delayed_fput_list`, и его закроет workqueue (см. главу 18). Поле
`f_task_work` объединено с `f_ra` и `f_llist` в union, потому что к моменту
закрытия состояние readahead уже не нужно.

Настоящее закрытие выполняет `__fput()`:

```c
// linux: fs/file_table.c
static void __fput(struct file *file)
{
	struct dentry *dentry = file->f_path.dentry;
	struct vfsmount *mnt = file->f_path.mnt;
	struct inode *inode = file->f_inode;
	fmode_t mode = file->f_mode;

	if (unlikely(!(file->f_mode & FMODE_OPENED)))
		goto out;

	might_sleep();

	fsnotify_close(file);
	/*
	 * The function eventpoll_release() should be the first called
	 * in the file cleanup chain.
	 */
	eventpoll_release(file);
	locks_remove_file(file);

	security_file_release(file);
	if (unlikely(file->f_flags & FASYNC)) {
		if (file->f_op->fasync)
			file->f_op->fasync(-1, file, 0);
	}
	if (file->f_op->release)
		file->f_op->release(inode, file);
	if (unlikely(S_ISCHR(inode->i_mode) && inode->i_cdev != NULL &&
		     !(mode & FMODE_PATH))) {
		cdev_put(inode->i_cdev);
	}
	fops_put(file->f_op);
	file_f_owner_release(file);
	put_file_access(file);
	dput(dentry);
	if (unlikely(mode & FMODE_NEED_UNMOUNT))
		dissolve_on_fput(mnt);
	mntput(mnt);
out:
	file_free(file);
}
```

Порядок здесь — обратный открытию. Сначала уведомляются наблюдатели
(`fsnotify_close()`: fsnotify — общий механизм уведомлений о событиях
с файлами, на котором построены интерфейсы inotify и fanotify; их
подписчики получают событие закрытия),
файл удаляется из всех экземпляров `epoll`, снимаются блокировки файлов
(`flock`/`fcntl`), принадлежавшие ему. Затем вызывается
`f_op->release` — функция драйвера или файловой системы, парная к
`f_op->open`; это единственное место, где драйвер узнаёт, что файл
закрыт окончательно. Потом отпускаются ссылки: на модуль (`fops_put()`),
на счётчики записи inode (`put_file_access()` уменьшает `i_writecount`),
на dentry и на mount. Отпуск dentry может оказаться последним, и тогда по
цепочке `dput()` → `iput()` → `iput_final()` удалится и inode — именно
так исчезает удалённый, но открытый файл из программы `names.c`.

Отсюда важная тонкость: `close(fd)` и «закрытие файла» — разные события.
`close()` освобождает ячейку таблицы и отпускает одну ссылку. Если на тот
же `struct file` ссылается ещё одна ячейка (после `dup()`) или таблица
другого процесса (после `fork()`), файл остаётся открытым, `release`
не вызывается, и, например, у pipe не появляется конец файла для
читателя. Это самая частая ошибка при работе с pipe: забытый в
дочернем процессе пишущий конец (глава 13).

## Таблица file descriptor

### `files_struct` и `fdtable`

Процесс обращается к открытым файлам по номерам. Номер — индекс
в таблице, на которую указывает `current->files`:

```c
// linux: include/linux/fdtable.h
struct fdtable {
	unsigned int max_fds;
	struct file __rcu **fd;      /* current fd array */
	unsigned long *close_on_exec;
	unsigned long *open_fds;
	unsigned long *full_fds_bits;
	struct rcu_head rcu;
};

/*
 * Open file table structure
 */
struct files_struct {
  /*
   * read mostly part
   */
	atomic_t count;
	bool resize_in_progress;
	wait_queue_head_t resize_wait;

	struct fdtable __rcu *fdt;
	struct fdtable fdtab;
  /*
   * written part on a separate cache line in SMP
   */
	spinlock_t file_lock ____cacheline_aligned_in_smp;
	unsigned int next_fd;
	unsigned long close_on_exec_init[1];
	unsigned long open_fds_init[1];
	unsigned long full_fds_bits_init[1];
	struct file __rcu * fd_array[NR_OPEN_DEFAULT];
};
```

Устройство двухуровневое. `struct fdtable` — собственно таблица:

- `max_fds` — её текущая ёмкость;
- `fd` — массив указателей на `struct file`, индекс — номер descriptor;
  пустая ячейка содержит `NULL`;
- `open_fds` — битовая карта занятых номеров: бит стоит, если номер
  выделен (даже если `struct file` в ячейку ещё не записан);
- `close_on_exec` — битовая карта флага close-on-exec. Флаг принадлежит
  ячейке, а не файлу: два номера, указывающие на один `struct file`, могут
  иметь разные значения этого флага;
- `full_fds_bits` — карта второго уровня: один бит на каждое машинное
  слово `open_fds`, стоит, если все 64 номера этого слова заняты. По ней
  поиск свободного номера перескакивает целые заполненные слова.

`struct files_struct` — обёртка, на которую указывает задача (task,
`task_struct`). В ней
счётчик `count` (сколько задач пользуются этой таблицей — потоки
процесса делят одну), указатель `fdt` на текущую таблицу и встроенная
таблица `fdtab` с массивом `fd_array` на `NR_OPEN_DEFAULT` = 64 ячейки
(`BITS_PER_LONG`) и однословными битовыми картами. Пока процесс открыл не
больше 64 файлов, `fdt` указывает на встроенную `fdtab`, и вся таблица
лежит в одном объекте без дополнительных выделений памяти. Большинство
процессов так и живут.

Поля разделены на «часто читаемые» и «изменяемые», причём последние
начинаются с новой строки кэша (`____cacheline_aligned_in_smp`): поиск
файла по номеру читает `fdt` при каждом `read()` и `write()` во всех
потоках процесса, а `file_lock` и `next_fd` меняются при каждом
`open()` и `close()`.

Посмотреть на таблицу снаружи можно через `/proc/PID/fd` (ячейки
и пути), `/proc/PID/fdinfo/N` (подробности о файле в ячейке) и строку
`FDSize` в `/proc/PID/status` (текущий `max_fds`). Вот как формируется
`fdinfo`:

```c
// linux: fs/proc/fd.c
	task_lock(task);
	files = task->files;
	if (files) {
		unsigned int fd = proc_fd(m->private);

		spin_lock(&files->file_lock);
		file = files_lookup_fd_locked(files, fd);
		if (file) {
			f_flags = file->f_flags;
			if (close_on_exec(fd, files))
				f_flags |= O_CLOEXEC;

			get_file(file);
			ret = 0;
		}
		spin_unlock(&files->file_lock);
	}
	task_unlock(task);
	put_task_struct(task);

	if (ret)
		return ret;

	seq_printf(m, "pos:\t%lli\nflags:\t0%o\nmnt_id:\t%i\nino:\t%lu\n",
		   (long long)file->f_pos, f_flags,
		   real_mount(file->f_path.mnt)->mnt_id,
		   file_inode(file)->i_ino);
```

Под `file_lock` код берёт `struct file` из ячейки и ссылку на неё
(`get_file()`), а флаги собирает из двух мест: `f_flags` из самого файла
и `O_CLOEXEC` — из битовой карты таблицы. Это наглядно показывает, где что
хранится. Затем печатаются позиция `f_pos`, флаги в восьмеричном виде,
идентификатор mount и номер inode.

### Выделение номера

POSIX требует, чтобы `open()` возвращал наименьший свободный номер. На
этом свойстве построены старые идиомы: `close(0); open("file")` гарантированно
даёт descriptor 0, то есть перенаправляет stdin. Выделяет номер
`alloc_fd()`:

```c
// linux: fs/file.c
static int alloc_fd(unsigned start, unsigned end, unsigned flags)
{
	struct files_struct *files = current->files;
	unsigned int fd;
	int error;
	struct fdtable *fdt;

	spin_lock(&files->file_lock);
repeat:
	fdt = files_fdtable(files);
	fd = start;
	if (fd < files->next_fd)
		fd = files->next_fd;

	if (likely(fd < fdt->max_fds))
		fd = find_next_fd(fdt, fd);

	/*
	 * N.B. For clone tasks sharing a files structure, this test
	 * will limit the total number of files that can be opened.
	 */
	error = -EMFILE;
	if (unlikely(fd >= end))
		goto out;

	if (unlikely(fd >= fdt->max_fds)) {
		error = expand_files(files, fd);
		if (error < 0)
			goto out;

		goto repeat;
	}

	if (start <= files->next_fd)
		files->next_fd = fd + 1;

	__set_open_fd(fd, fdt, flags & O_CLOEXEC);
	error = fd;
	VFS_BUG_ON(rcu_access_pointer(fdt->fd[fd]) != NULL);

out:
	spin_unlock(&files->file_lock);
	return error;
}
```

1. Всё выполняется под spinlock `file_lock`: выделение номеров в потоках
   одного процесса сериализовано.
2. `next_fd` — подсказка: все номера ниже неё точно заняты. Поиск начинается
   с большего из `start` (для `open()` это 0, для `fcntl(F_DUPFD, n)` — n)
   и `next_fd`. При `close()` подсказка сдвигается вниз, если закрыт номер
   ниже неё (`__put_unused_fd()`).
3. `find_next_fd()` ищет первый нулевой бит в `open_fds`, используя
   `full_fds_bits`, чтобы пропускать заполненные слова целиком.
4. Если найденный номер не меньше `end`, — а `end` для `open()` равен
   мягкому лимиту `RLIMIT_NOFILE`, — возвращается `EMFILE`. Лимит, таким
   образом, ограничивает не число открытых файлов, а величину номера.
5. Если номер не помещается в текущую таблицу, она расширяется
   (`expand_files()`), и поиск повторяется: пока таблица менялась,
   блокировка отпускалась, и состояние могло измениться.
6. Бит номера ставится в `open_fds`, а при `O_CLOEXEC` — и в
   `close_on_exec`. Ячейка `fd[fd]` остаётся пустой: номер зарезервирован,
   но файла в нём ещё нет. Записывает файл позже `fd_install()`.

Разделение «зарезервировать номер» и «установить файл» — ключевое для
корректности. Номер резервируется в самом начале `open()`, а файл
появляется в таблице только в самом конце, когда он полностью открыт.
Между этими моментами другой поток того же процесса не может ни получить
тот же номер (бит занят), ни увидеть недооткрытый файл (ячейка пуста,
и `read()` по этому номеру получит `EBADF`).

### Рост таблицы

Расширение таблицы делает `expand_fdtable()`: выделяет новую `fdtable`
нужного размера, копирует в неё указатели и битовые карты и подменяет
указатель `files->fdt`. Размер выбирается в `alloc_fdtable()`:

```c
// linux: fs/file.c
	if (IS_ENABLED(CONFIG_32BIT) && slots_wanted < 256)
		nr = 256;
	else
		nr = roundup_pow_of_two(slots_wanted);
	/*
	 * Note that this can drive nr *below* what we had passed if sysctl_nr_open
	 * had been set lower between the check in expand_files() and here.
	 *
	 * We make sure that nr remains a multiple of BITS_PER_LONG - otherwise
	 * bitmaps handling below becomes unpleasant, to put it mildly...
	 */
	if (unlikely(nr > sysctl_nr_open)) {
		nr = round_down(sysctl_nr_open, BITS_PER_LONG);
		if (nr < slots_wanted)
			return ERR_PTR(-EMFILE);
	}
```

Ёмкость — ближайшая степень двойки, не меньшая требуемой; сверху её
ограничивает `/proc/sys/fs/nr_open` — системный потолок для
`RLIMIT_NOFILE`. Старая таблица освобождается через RCU (`call_rcu()`),
потому что поиск файла по номеру читает её без блокировок. Проверим
программой `fdsize.c`:

```c
{{#include ../../examples/14-vfs/fdsize.c:main}}
```

```text
$ build/fdsize
start: FDSize=64
open() = 64: FDSize 64 -> 128
open() = 128: FDSize 128 -> 256
open() = 256: FDSize 256 -> 512
opened up to fd 303
dup2(0, 5000) = 5000: FDSize=8192
dup2(0, RLIMIT_NOFILE=524288): Bad file descriptor
RLIMIT_NOFILE=64, all fds below 64 busy, open(): Too many open files
after close(10), open() = 10
```

Встроенной таблицы хватает на номера 0–63; номер 64 требует 65 ячеек,
и ёмкость становится 128, потом 256 и 512. `dup2()` на номер 5000
расширяет таблицу сразу до 8192: таблица всегда плотная, и номер
5000 требует массива из 5001 указателя, даже если остальные ячейки пусты.
Поэтому большие номера descriptor стоят памяти: таблица на миллион
номеров — это 8 МиБ одних указателей. Номер, равный мягкому лимиту
`RLIMIT_NOFILE` (у нас 524288), `dup2()` отвергает с `EBADF` — так
требует POSIX для неправильного номера. Последние строки показывают,
что лимит ограничивает именно номера: после понижения `RLIMIT_NOFILE`
до 64 открыть новый файл нельзя, хотя под номерами выше 64 уже открыты
сотни файлов, но после `close(10)` свободный номер 10 снова выдаётся.

### От номера к `struct file`

Каждый `read()`, `write()`, `fstat()` начинается с поиска `struct file`
по номеру. Это самая частая операция с таблицей, и она выполняется без
блокировок:

```c
// linux: fs/file.c
static inline struct file *__fget_files_rcu(struct files_struct *files,
       unsigned int fd, fmode_t mask)
{
	for (;;) {
		struct file *file;
		struct fdtable *fdt = rcu_dereference_raw(files->fdt);
		struct file __rcu **fdentry;
		unsigned long nospec_mask;

		/* Mask is a 0 for invalid fd's, ~0 for valid ones */
		nospec_mask = array_index_mask_nospec(fd, fdt->max_fds);

		/*
		 * fdentry points to the 'fd' offset, or fdt->fd[0].
		 * Loading from fdt->fd[0] is always safe, because the
		 * array always exists.
		 */
		fdentry = fdt->fd + (fd & nospec_mask);

		/* Do the load, then mask any invalid result */
		file = rcu_dereference_raw(*fdentry);
		file = (void *)(nospec_mask & (unsigned long)file);
		if (unlikely(!file))
			return NULL;
		/* ... */
		if (unlikely(!file_ref_get(&file->f_ref)))
			continue;
		/* ... */
		if (unlikely(file != rcu_dereference_raw(*fdentry)) ||
		    unlikely(rcu_dereference_raw(files->fdt) != fdt)) {
			fput(file);
			continue;
		}

		/*
		 * This isn't the file we're looking for or we're not
		 * allowed to get a reference to it.
		 */
		if (unlikely(file->f_mode & mask)) {
			fput(file);
			return NULL;
		}
```

1. Таблица читается под RCU. Таблицу могут параллельно заменить на большую,
   но старая не будет освобождена до конца RCU-секции.
2. Номер — значение из user space, и проверка границы `fd < max_fds`
   сделана без условного перехода: `array_index_mask_nospec()` даёт маску
   из всех единиц, если номер допустим, и ноль, если нет. Обычное `if`
   процессор мог бы спекулятивно «проскочить» и прочитать память за
   концом массива — это атака Spectre v1, и такая маска лишает её смысла:
   даже при спекулятивном выполнении индекс будет нулевым.
3. Из ячейки читается указатель. Если ячейка пуста — `NULL`, и вызов
   вернёт `EBADF`.
4. Указатель надо превратить в ссылку: `file_ref_get()` увеличивает счётчик,
   но только если он ещё не ноль. Если файл уже закрывается, попытка
   повторяется с начала.
5. Между чтением ячейки и взятием ссылки другой поток мог закрыть этот номер
   и открыть другой файл, который ядро выделило по тому же адресу
   (`filp` — slab с `SLAB_TYPESAFE_BY_RCU`: память может быть заново
   использована под другую `struct file` прямо во время RCU-секции).
   Поэтому после взятия ссылки ячейка и указатель на таблицу перечитываются:
   если что-то изменилось, ссылка отпускается, и всё начинается сначала.
6. `mask` отсекает файлы, которые нельзя использовать в этой операции.
   Обычный `fdget()` передаёт `FMODE_PATH`: descriptor, открытый
   с `O_PATH`, — это только ссылка на место в дереве, и `read()` по нему
   вернёт `EBADF`.

Но даже эту работу ядро старается не делать. Для однопоточного процесса
есть ещё более быстрый путь:

```c
// linux: fs/file.c
static inline struct fd __fget_light(unsigned int fd, fmode_t mask)
{
	struct files_struct *files = current->files;
	struct file *file;
	/* ... */
	if (likely(atomic_read_acquire(&files->count) == 1)) {
		file = files_lookup_fd_raw(files, fd);
		if (!file || unlikely(file->f_mode & mask))
			return EMPTY_FD;
		return BORROWED_FD(file);
	} else {
		file = __fget_files(files, fd, mask);
		if (!file)
			return EMPTY_FD;
		return CLONED_FD(file);
	}
}
```

Если таблицей пользуется только текущая задача (`count` == 1), никто,
кроме неё самой, не может закрыть этот номер во время системного вызова.
Значит, ссылку можно не брать: файл «одалживается» (`BORROWED_FD`) на время
вызова, и ни одной атомарной операции не выполняется. Многопоточный
процесс так не может — соседний поток мог бы сделать `close()` —
и платит за `file_ref_get()` и `fput()` на каждом вызове. Результат
упакован в `struct fd`: указатель на файл и бит «ссылку надо отпустить»
в младших битах, которые `fdput()` проверит в конце.

### `dup()`, `fork()` и close-on-exec

Теперь мы знаем достаточно, чтобы точно сказать, что делят процессы и
descriptor. Программа `fdtable.c` проверяет это экспериментом:

```c
{{#include ../../examples/14-vfs/fdtable.c:main}}
```

```text
$ build/fdtable
1. the lowest free number is taken
  open x3 -> 3 4 5
  close(4), open -> 4
2. dup() shares struct file, a second open() does not
  read 5 bytes via fd 3: pos(3)=5 pos(dup 6)=5 pos(other open 4)=0
3. fork() copies the table, the files are shared
  child read 5 bytes via fd 3: parent sees pos=10
4. flags: O_CLOEXEC is a table bit, O_APPEND is in struct file
  fdinfo 7:  pos: 0  flags: 02102001  mnt_id: 5926  ino: 5
  fdinfo 8:  pos: 0  flags: 0102001  mnt_id: 5926  ino: 5
```

1. Номера 0–2 заняты стандартными потоками, поэтому первые три `open()`
   дают 3, 4, 5. После `close(4)` следующий `open()` снова получает 4:
   `next_fd` сдвинулся вниз, и `find_next_fd()` нашёл дырку.
2. `dup(3)` записал в свободную ячейку 6 указатель на тот же `struct file`
   и увеличил его счётчик ссылок. Чтение через номер 3 сдвинуло позицию
   и для номера 6 — позиция у них одна, потому что файл один. Номер 4
   открыт отдельным `open()` того же файла: свой `struct file`, своя
   позиция, по-прежнему 0.
3. `fork()` создал для потомка новую `files_struct` функцией `dup_fd()`:
   скопировал битовые карты, скопировал указатели и для каждого файла
   вызвал `get_file()`. Таблицы у родителя и потомка разные (потомок может
   закрывать и открывать номера, не влияя на родителя), а файлы — общие.
   Поэтому потомок, прочитав 5 байтов, сдвинул позицию и для родителя:
   5 + 5 = 10. Так работают перенаправления в shell: `(echo a; echo b) > f`
   — оба процесса пишут через один `struct file`, и второй не затирает
   первого. Потоки же, создаваемые с `CLONE_FILES`, не копируют таблицу,
   а делят одну `files_struct` (её `count` равен числу потоков).
4. В восьмеричных флагах `02102001` видны `O_CLOEXEC` (02000000),
   `O_LARGEFILE` (0100000, на 64-битной системе ядро ставит его всегда),
   `O_APPEND` (02000) и `O_WRONLY` (1). После `dup()` у нового номера тот
   же `struct file` — и тот же `O_APPEND`, — но без `O_CLOEXEC`: флаг
   close-on-exec хранится в битовой карте таблицы, и `dup()` его не
   копирует, как и требует POSIX.

Close-on-exec нужен из-за `execve()`. Новая программа наследует таблицу
descriptor старой целиком (это основа перенаправлений: shell открывает
файл как descriptor 1 и делает `execve()`), но наследовать всё подряд
опасно: descriptor с секретным ключом или сокетом базы данных, открытый
библиотекой, утечёт в запущенную программу. Перед загрузкой новой
программы `execve()` вызывает `do_close_on_exec()`, который закрывает все
номера с установленным битом в `close_on_exec`. Флаг лучше ставить сразу
при открытии (`O_CLOEXEC`), а не потом через `fcntl(F_SETFD, FD_CLOEXEC)`:
между `open()` и `fcntl()` другой поток может сделать `fork()` и
`execve()`, и descriptor утечёт.

Наконец, `close_range(first, last, flags)` закрывает целый диапазон
номеров одним вызовом (или, с флагом `CLOSE_RANGE_CLOEXEC`, только
ставит им close-on-exec). Его используют перед `execve()` демоны и
`systemd`, чтобы не перебирать в цикле миллион возможных номеров.

## Путь `open()`

### Вход: флаги, имя, номер

Теперь пройдём весь путь вызова `open()` от системного вызова до нового
номера descriptor. В glibc и `open()`, и `fopen()` в итоге делают системный
вызов `openat(AT_FDCWD, path, flags, mode)`: старый `open(2)` ядро тоже
поддерживает, но на x86-64 библиотека им не пользуется. Обработчики
обоих вызовов и нового `openat2()` сходятся в одной функции:

```c
// linux: fs/open.c
static int do_sys_openat2(int dfd, const char __user *filename,
			  struct open_how *how)
{
	struct open_flags op;
	int err = build_open_flags(how, &op);
	if (unlikely(err))
		return err;

	CLASS(filename, name)(filename);
	return FD_ADD(how->flags, do_file_open(dfd, name, &op));
}

int do_sys_open(int dfd, const char __user *filename, int flags, umode_t mode)
{
	struct open_how how = build_open_how(flags, mode);
	return do_sys_openat2(dfd, filename, &how);
}
/* ... */
SYSCALL_DEFINE4(openat, int, dfd, const char __user *, filename, int, flags,
		umode_t, mode)
{
	if (force_o_largefile())
		flags |= O_LARGEFILE;
	return do_sys_open(dfd, filename, flags, mode);
}
```

Короткая функция делает три вещи.

Первое — `build_open_flags()` переводит флаги `open()` во внутреннее
описание `struct open_flags`. Пользовательские флаги смешивают в одном
числе очень разные вещи: режим доступа (`O_RDONLY`/`O_WRONLY`/`O_RDWR`),
поведение поиска пути (`O_NOFOLLOW`, `O_DIRECTORY`), намерения
(`O_CREAT`, `O_EXCL`, `O_TRUNC`) и свойства будущего открытого файла
(`O_APPEND`, `O_NONBLOCK`, `O_CLOEXEC`). Функция раскладывает их по полям:

```c
// linux: fs/open.c
	op->open_flag = flags;

	/* O_TRUNC implies we need access checks for write permissions */
	if (flags & O_TRUNC)
		acc_mode |= MAY_WRITE;

	/* Allow the LSM permission hook to distinguish append
	   access from general write access. */
	if (flags & O_APPEND)
		acc_mode |= MAY_APPEND;

	op->acc_mode = acc_mode;

	op->intent = flags & O_PATH ? 0 : LOOKUP_OPEN;

	if (flags & O_CREAT) {
		op->intent |= LOOKUP_CREATE;
		if (flags & O_EXCL) {
			op->intent |= LOOKUP_EXCL;
			flags |= O_NOFOLLOW;
		}
	}

	if (flags & O_DIRECTORY)
		lookup_flags |= LOOKUP_DIRECTORY;
	if (!(flags & O_NOFOLLOW))
		lookup_flags |= LOOKUP_FOLLOW;
```

- `acc_mode` — какие права нужно проверить: `MAY_READ`, `MAY_WRITE`
  (вычислены из режима доступа макросом `ACC_MODE()`). `O_TRUNC` требует
  права записи даже при `O_RDONLY`: обрезать файл — это запись.
  `MAY_APPEND` нужен модулям безопасности, которые могут разрешать
  дописывание в лог, но запрещать перезапись.
- `intent` — намерения, которые получит последний шаг поиска:
  `LOOKUP_OPEN`, `LOOKUP_CREATE`, `LOOKUP_EXCL`. Некоторым файловым
  системам (NFS) важно знать заранее, что имя ищут, чтобы создать: тогда
  поиск и создание можно сделать одним запросом к серверу.
- `lookup_flags` — правила поиска: следовать ли символической ссылке
  в последнем компоненте (`LOOKUP_FOLLOW`; его снимает `O_NOFOLLOW`),
  обязан ли результат быть каталогом (`LOOKUP_DIRECTORY`). Заметим, что
  `O_CREAT|O_EXCL` неявно добавляет `O_NOFOLLOW`: «создай новый файл»
  не должно превращаться в «открой то, на что указывает подложенная
  злоумышленником ссылка».

Выше по функции ещё несколько проверок: недопустимые сочетания
(`O_DIRECTORY|O_CREAT` — `EINVAL`), обязательность `O_DIRECTORY` и права
записи для `O_TMPFILE`, сужение флагов для `O_PATH`, превращение
`O_SYNC` в `__O_SYNC|O_DSYNC`. Отдельно стоит `O_CLOEXEC`: он вычищается
из флагов открытия (`strip`), потому что относится не к файлу, а к ячейке
таблицы, и будет использован позже при выделении номера.

Второе — копирование пути из user space. `CLASS(filename, name)(filename)`
— это объявление переменной с автоматической очисткой (механизм
`cleanup.h` ядра: при выходе из области видимости для неё вызовется
`putname()`), а инициализатором служит `getname()`. Он выделяет
`struct filename` из slab-кэша `names_cache` и копирует строку из
user space функцией `strncpy_from_user()`. Объект занимает 192 байта,
и короткие пути (примерно до 170 символов) помещаются прямо в него;
для длинных выделяется буфер на `PATH_MAX` = 4096 байтов, и путь длиннее
даёт `ENAMETOOLONG`. Пустая строка — `ENOENT` (кроме вызовов с
`AT_EMPTY_PATH`). Копия нужна не только потому, что ядро не может
работать с памятью процесса как со своей: другой поток мог бы
изменить строку посреди поиска, и проверка прав прошла бы для одного
пути, а открылся бы другой.

Третье — макрос `FD_ADD()`, который сначала резервирует номер, а потом
вычисляет `do_file_open()`:

```c
// linux: include/linux/file.h
#define __FD_PREPARE_INIT(_fd_flags, _file_owned)                 \
	({                                                        \
		struct fd_prepare fdf = {                         \
			.__fd = get_unused_fd_flags((_fd_flags)), \
		};                                                \
		if (likely(fdf.__fd >= 0))                        \
			fdf.__file = (_file_owned);               \
		fdf.err = ACQUIRE_ERR(fd_prepare, &fdf);          \
		fdf;                                              \
	})
```

`get_unused_fd_flags()` — обёртка над `alloc_fd()` с `start` = 0 и `end`,
равным текущему мягкому лимиту `RLIMIT_NOFILE` (`rlimit(RLIMIT_NOFILE)`);
эту функцию мы разобрали: номер выбран и помечен занятым, ячейка пуста. Если
номера нет — `EMFILE`, и путь даже не ищется. Если номер есть, вызывается
`do_file_open()`. Если открытие удалось, `fd_publish()` вызывает
`fd_install()` и записывает файл в ячейку; если нет — деструктор класса
`fd_prepare` вернёт номер (`put_unused_fd()`) и закроет файл. Раньше это
был обычный код с явной обработкой ошибок; макрос появился, чтобы ни
одна из десятков функций ядра, создающих descriptor, не забыла вернуть
номер на пути ошибки.

### `nameidata` и начальная точка

`do_file_open()` готовит структуру состояния поиска и запускает его до
трёх раз:

```c
// linux: fs/namei.c
struct file *do_file_open(int dfd, struct filename *pathname,
		const struct open_flags *op)
{
	struct nameidata nd;
	int flags = op->lookup_flags;
	struct file *filp;

	if (IS_ERR(pathname))
		return ERR_CAST(pathname);
	set_nameidata(&nd, dfd, pathname, NULL);
	filp = path_openat(&nd, op, flags | LOOKUP_RCU);
	if (unlikely(filp == ERR_PTR(-ECHILD)))
		filp = path_openat(&nd, op, flags);
	if (unlikely(filp == ERR_PTR(-ESTALE)))
		filp = path_openat(&nd, op, flags | LOOKUP_REVAL);
	restore_nameidata();
	return filp;
}
```

Это вся стратегия path lookup в шести строках. Первая попытка — с флагом
`LOOKUP_RCU`, быстрым режимом без блокировок и ссылок. Если по дороге
встретилось что-то, с чем этот режим не справляется, и перейти в обычный
режим «на ходу» не удалось, поиск возвращает специальную ошибку `ECHILD`,
и вся операция повторяется в обычном режиме REF-walk. Если сетевая
файловая система сообщила `ESTALE` (её кэшированный dentry устарел — на
сервере файл заменили), делается третья попытка с `LOOKUP_REVAL`:
перепроверить каждый dentry у сервера, не доверяя кэшу.

Состояние поиска — `struct nameidata`, она живёт на стеке ядра:

```c
// linux: fs/namei.c
struct nameidata {
	struct path	path;
	struct qstr	last;
	struct path	root;
	struct inode	*inode; /* path.dentry.d_inode */
	unsigned int	flags, state;
	unsigned	seq, next_seq, m_seq, r_seq;
	int		last_type;
	unsigned	depth;
	int		total_link_count;
	struct saved {
		struct path link;
		struct delayed_call done;
		const char *name;
		unsigned seq;
	} *stack, internal[EMBEDDED_LEVELS];
	struct filename	*name;
	const char *pathname;
	struct nameidata *saved;
	unsigned	root_seq;
	int		dfd;
	vfsuid_t	dir_vfsuid;
	umode_t		dir_mode;
} __randomize_layout;
```

- `path` — где мы сейчас: пара (mount, dentry) текущего каталога поиска;
  `inode` — его inode.
- `last` — текущий компонент пути (указатель в строку, длина, хеш),
  `last_type` — его вид: обычное имя (`LAST_NORM`), `.` (`LAST_DOT`),
  `..` (`LAST_DOTDOT`) или корень (`LAST_ROOT`).
- `root` — корень, выше которого подниматься нельзя: обычно корень
  процесса (`current->fs->root`, его меняет `chroot()`), а для
  `openat2()` с `RESOLVE_IN_ROOT` — каталог `dfd`.
- `seq`, `next_seq` — значения `d_seq` текущего и следующего dentry,
  прочитанные в режиме RCU; `m_seq` и `r_seq` — значения глобальных
  счётчиков `mount_lock` и `rename_lock` на начало поиска. По ним RCU-walk
  проверяет, что за время прохода не было монтирований и
  переименований, которые могли бы сделать результат неверным.
- `stack`, `depth` — стек вложенных символических ссылок: если внутри
  пути встретилась ссылка, остаток исходного пути откладывается на стек,
  и поиск продолжается по тексту ссылки. Первые два уровня
  (`EMBEDDED_LEVELS` = 2) хранятся прямо в структуре, глубже — в
  выделяемом массиве на 40 элементов. `total_link_count` считает все
  пройденные ссылки.

`path_openat()` выделяет пустую `struct file` и гоняет основной цикл:

```c
// linux: fs/namei.c
static struct file *path_openat(struct nameidata *nd,
			const struct open_flags *op, unsigned flags)
{
	struct file *file;
	int error;

	file = alloc_empty_file(op->open_flag, current_cred());
	if (IS_ERR(file))
		return file;

	if (unlikely(file->f_flags & __O_TMPFILE)) {
		error = do_tmpfile(nd, flags, op, file);
	} else if (unlikely(file->f_flags & O_PATH)) {
		error = do_o_path(nd, flags, file);
	} else {
		const char *s = path_init(nd, flags);
		while (!(error = link_path_walk(s, nd)) &&
		       (s = open_last_lookups(nd, file, op)) != NULL)
			;
		if (!error)
			error = do_open(nd, file, op);
		terminate_walk(nd);
	}
	/* ... */
```

`path_init()` выбирает начальную точку, `link_path_walk()` проходит все
компоненты, кроме последнего, `open_last_lookups()` обрабатывает
последний (и если последний оказался символической ссылкой, возвращает
её текст, и цикл повторяется с `link_path_walk()` по этому тексту),
`do_open()` открывает найденное. `terminate_walk()` отпускает всё, что
поиск держал. `O_TMPFILE` и `O_PATH` идут своими короткими путями.

Начальная точка зависит от первого символа пути и от `dfd`:

```c
// linux: fs/namei.c
	nd->m_seq = __read_seqcount_begin(&mount_lock.seqcount);
	nd->r_seq = __read_seqcount_begin(&rename_lock.seqcount);
	smp_rmb();
	/* ... */
	/* Absolute pathname -- fetch the root (LOOKUP_IN_ROOT uses nd->dfd). */
	if (*s == '/' && likely(!(flags & LOOKUP_IN_ROOT))) {
		error = nd_jump_root(nd);
		if (unlikely(error))
			return ERR_PTR(error);
		return s;
	}

	/* Relative pathname -- get the starting-point it is relative to. */
	if (nd->dfd == AT_FDCWD) {
		if (flags & LOOKUP_RCU) {
			struct fs_struct *fs = current->fs;
			unsigned seq;

			do {
				seq = read_seqbegin(&fs->seq);
				nd->path = fs->pwd;
				nd->inode = nd->path.dentry->d_inode;
				nd->seq = __read_seqcount_begin(&nd->path.dentry->d_seq);
			} while (read_seqretry(&fs->seq, seq));
		} else {
			get_fs_pwd(current->fs, &nd->path);
			nd->inode = nd->path.dentry->d_inode;
		}
	} else {
		/* Caller must check execute permissions on the starting path component */
		CLASS(fd_raw, f)(nd->dfd);
		struct dentry *dentry;

		if (fd_empty(f))
			return ERR_PTR(-EBADF);
		/* ... */
		dentry = fd_file(f)->f_path.dentry;

		if (*s && unlikely(!d_can_lookup(dentry)))
			return ERR_PTR(-ENOTDIR);

		nd->path = fd_file(f)->f_path;
```

Сначала запоминаются счётчики `mount_lock` и `rename_lock`. Затем:
абсолютный путь начинается с корня процесса (`nd_jump_root()` берёт
`current->fs->root`); относительный с `AT_FDCWD` — с текущего каталога
процесса (`current->fs->pwd`), а относительный с настоящим `dfd` — с того
каталога, на который указывает этот descriptor. Корень и текущий каталог —
это `struct path` в `struct fs_struct`, общей для потоков процесса, и
в режиме RCU они читаются под seqlock `fs->seq`: если параллельно кто-то
выполнил `chdir()`, чтение повторится.

Вызовы семейства `*at()` (`openat()`, `fstatat()`, `unlinkat()`) нужны
именно для того, чтобы начинать поиск с каталога, который уже открыт.
Это решает две задачи: поиск короче (не надо заново проходить весь путь
до каталога), и он надёжен — открытый descriptor указывает на тот же
каталог, даже если путь к нему переименовали или подменили.

### Цикл по компонентам

`link_path_walk()` идёт по строке пути слева направо:

```c
// linux: fs/namei.c
	/* At this point we know we have a real path component. */
	for(;;) {
		struct mnt_idmap *idmap;
		const char *link;
		unsigned long lastword;

		idmap = mnt_idmap(nd->path.mnt);
		err = may_lookup(idmap, nd);
		if (unlikely(err))
			return err;

		nd->last.name = name;
		name = hash_name(nd, name, &lastword);

		switch(lastword) {
		case LAST_WORD_IS_DOTDOT:
			nd->last_type = LAST_DOTDOT;
			nd->state |= ND_JUMPED;
			break;

		case LAST_WORD_IS_DOT:
			nd->last_type = LAST_DOT;
			break;

		default:
			nd->last_type = LAST_NORM;
			nd->state &= ~ND_JUMPED;

			struct dentry *parent = nd->path.dentry;
			if (unlikely(parent->d_flags & DCACHE_OP_HASH)) {
				err = parent->d_op->d_hash(parent, &nd->last);
				if (err < 0)
					return err;
			}
		}

		if (!*name)
			goto OK;
		/*
		 * If it wasn't NUL, we know it was '/'. Skip that
		 * slash, and continue until no more slashes.
		 */
		do {
			name++;
		} while (unlikely(*name == '/'));
		if (unlikely(!*name)) {
OK:
			/* pathname or trailing symlink, done */
			if (likely(!depth)) {
				nd->dir_vfsuid = i_uid_into_vfsuid(idmap, nd->inode);
				nd->dir_mode = nd->inode->i_mode;
				nd->flags &= ~LOOKUP_PARENT;
				return 0;
			}
			/* last component of nested symlink */
			name = nd->stack[--depth].name;
			link = walk_component(nd, 0);
		} else {
			/* not the last component */
			link = walk_component(nd, WALK_MORE);
		}
		if (unlikely(link)) {
			if (IS_ERR(link))
				return PTR_ERR(link);
			/* a symlink to follow */
			nd->stack[depth++].name = name;
			name = link;
			continue;
		}
		if (unlikely(!d_can_lookup(nd->path.dentry))) {
			if (nd->flags & LOOKUP_RCU) {
				if (!try_to_unlazy(nd))
					return -ECHILD;
			}
			return -ENOTDIR;
		}
	}
```

Каждая итерация обрабатывает один компонент.

1. `may_lookup()` проверяет право поиска (бит `x`) в текущем каталоге.
   Чтобы пройти через каталог, нужно право исполнения на него; права на
   чтение (список имён) для этого не нужны. В режиме RCU проверка идёт
   с флагом `MAY_NOT_BLOCK`: если для ответа надо уснуть (например,
   прочитать ACL с диска), она вернёт `ECHILD`, и поиск попробует
   перейти в обычный режим.
2. `hash_name()` за один проход находит конец компонента (следующий `/`
   или конец строки) и вычисляет хеш, читая строку по машинному слову,
   а не по байту, и смешивая в хеш адрес родительского dentry. Попутно
   она распознаёт `.` и `..`: для имени в одно слово возвращается само
   слово, и сравнение с константами `LAST_WORD_IS_DOT` и
   `LAST_WORD_IS_DOTDOT` — одно сравнение целых чисел.
3. Если у каталога своя функция хеширования (`DCACHE_OP_HASH`; так
   делают файловые системы без учёта регистра, например vfat), хеш
   пересчитывается ею: имена `README` и `readme` должны совпасть.
4. Повторяющиеся `/` пропускаются: `a//b` и `a/b` — один путь.
5. Если компонент последний, цикл заканчивается, не обрабатывая его:
   последним компонентом займётся вызывающий, ведь только он знает,
   что с ним делать (открыть, создать, удалить). `link_path_walk()`
   оставляет в `nd->path` родительский каталог, а в `nd->last` — имя.
6. Иначе `walk_component()` переходит к следующему компоненту. Если он
   оказался символической ссылкой, функция возвращает текст ссылки;
   остаток пути кладётся на стек, и цикл продолжается по тексту ссылки.
   Когда текст ссылки кончится, вершина стека вернёт остаток исходного
   пути.
7. Каждый пройденный промежуточный компонент обязан быть каталогом;
   иначе `ENOTDIR` (путь `/etc/passwd/x`).

### `lookup_fast()` и `lookup_slow()`

`walk_component()` ищет компонент сначала в dcache, потом в файловой
системе:

```c
// linux: fs/namei.c
static __always_inline const char *walk_component(struct nameidata *nd, int flags)
{
	struct dentry *dentry;
	/*
	 * "." and ".." are special - ".." especially so because it has
	 * to be able to know about the current root directory and
	 * parent relationships.
	 */
	if (unlikely(nd->last_type != LAST_NORM)) {
		if (unlikely(nd->depth) && !(flags & WALK_MORE))
			put_link(nd);
		return handle_dots(nd, nd->last_type);
	}
	dentry = lookup_fast(nd);
	if (IS_ERR(dentry))
		return ERR_CAST(dentry);
	if (unlikely(!dentry)) {
		dentry = lookup_slow(&nd->last, nd->path.dentry, nd->flags);
		if (IS_ERR(dentry))
			return ERR_CAST(dentry);
	}
	if (unlikely(nd->depth) && !(flags & WALK_MORE))
		put_link(nd);
	return step_into(nd, flags, dentry);
}
```

`.` и `..` обрабатываются отдельно (`handle_dots()`), обычное имя ищется
`lookup_fast()`, а при промахе — `lookup_slow()`. Найденный dentry
передаётся `step_into()`, который делает его текущим, попутно проверяя,
не точка ли это монтирования и не символическая ли ссылка.

```c
// linux: fs/namei.c
static struct dentry *lookup_fast(struct nameidata *nd)
{
	struct dentry *dentry, *parent = nd->path.dentry;
	int status = 1;
	/* ... */
	if (nd->flags & LOOKUP_RCU) {
		dentry = __d_lookup_rcu(parent, &nd->last, &nd->next_seq);
		if (unlikely(!dentry)) {
			if (!try_to_unlazy(nd))
				return ERR_PTR(-ECHILD);
			return NULL;
		}

		/*
		 * This sequence count validates that the parent had no
		 * changes while we did the lookup of the dentry above.
		 */
		if (read_seqcount_retry(&parent->d_seq, nd->seq))
			return ERR_PTR(-ECHILD);

		status = d_revalidate(nd->inode, &nd->last, dentry, nd->flags);
		if (likely(status > 0))
			return dentry;
		if (!try_to_unlazy_next(nd, dentry))
			return ERR_PTR(-ECHILD);
		if (status == -ECHILD)
			/* we'd been told to redo it in non-rcu mode */
			status = d_revalidate(nd->inode, &nd->last,
					      dentry, nd->flags);
	} else {
		dentry = __d_lookup(parent, &nd->last);
		if (unlikely(!dentry))
			return NULL;
		status = d_revalidate(nd->inode, &nd->last, dentry, nd->flags);
	}
	/* ... */
```

В режиме RCU: `__d_lookup_rcu()`, разобранный выше, ищет dentry по
хешу и запоминает его `d_seq` в `nd->next_seq`. Не найдя, поиск обязан
спросить файловую систему, а это может спать, поэтому выполняется
`try_to_unlazy()` — переход в режим со ссылками; при неудаче — `ECHILD`
и повтор всего поиска. Найдя, функция проверяет `d_seq` родителя: если
родителя за это время переименовали, найденное может быть неверным.
Затем `d_revalidate()`: файловые системы, у которых содержимое может
измениться «за спиной» ядра (NFS, FUSE, procfs для `/proc/PID`),
проверяют, что кэшированный dentry всё ещё действителен; у локальных
файловых систем этой функции нет, и проверка ничего не стоит.

В обычном режиме вместо `__d_lookup_rcu()` используется `__d_lookup()`,
который берёт ссылку на найденный dentry под его spinlock.

Если dentry в кэше нет, вызывается `lookup_slow()`:

```c
// linux: fs/namei.c
static struct dentry *__lookup_slow(const struct qstr *name,
				    struct dentry *dir,
				    unsigned int flags)
{
	struct dentry *dentry, *old;
	struct inode *inode = dir->d_inode;
	DECLARE_WAIT_QUEUE_HEAD_ONSTACK(wq);

	/* Don't go there if it's already dead */
	if (unlikely(IS_DEADDIR(inode)))
		return ERR_PTR(-ENOENT);
again:
	dentry = d_alloc_parallel(dir, name, &wq);
	if (IS_ERR(dentry))
		return dentry;
	if (unlikely(!d_in_lookup(dentry))) {
		int error = d_revalidate(inode, name, dentry, flags);
		if (unlikely(error <= 0)) {
			if (!error) {
				d_invalidate(dentry);
				dput(dentry);
				goto again;
			}
			dput(dentry);
			dentry = ERR_PTR(error);
		}
	} else {
		old = inode->i_op->lookup(inode, dentry, flags);
		d_lookup_done(dentry);
		if (unlikely(old)) {
			dput(dentry);
			dentry = old;
		}
	}
	return dentry;
}

static noinline struct dentry *lookup_slow(const struct qstr *name,
				  struct dentry *dir,
				  unsigned int flags)
{
	struct inode *inode = dir->d_inode;
	struct dentry *res;
	inode_lock_shared(inode);
	res = __lookup_slow(name, dir, flags);
	inode_unlock_shared(inode);
	return res;
}
```

1. `lookup_slow()` берёт `i_rwsem` каталога на чтение: искать в каталоге
   могут многие одновременно, но создание и удаление имён (которые берут
   её на запись) в это время невозможны.
2. `d_alloc_parallel()` решает проблему параллельных промахов. Если два
   потока одновременно ищут одно и то же отсутствующее в кэше имя, нельзя
   дважды спрашивать файловую систему и создавать два dentry. Функция
   выделяет новый dentry и помещает его в отдельную таблицу
   «ищущихся сейчас» (`in_lookup_hashtable`); второй поток найдёт его
   там, уснёт на очереди ожидания `wq` и проснётся с готовым результатом.
   Если пока мы выделяли память, кто-то уже вставил dentry в основной кэш,
   функция вернёт его — тогда `d_in_lookup()` ложно, и остаётся только
   `d_revalidate()`.
3. Если dentry новый, вызывается `inode->i_op->lookup` файловой системы
   — та самая функция, где ext4 ищет имя в каталоге на диске, а ramfs
   отвечает «нет». Файловая система либо заполняет dentry (inode или
   `NULL` для negative), либо возвращает другой, уже существующий dentry
   того же inode (`old`; так бывает с каталогами, у которых может быть
   только одно имя).
4. `d_lookup_done()` убирает dentry из таблицы ищущихся и будит ждущих.

### RCU-walk и REF-walk

Мы уже несколько раз встречали два режима поиска. Соберём их вместе,
потому что это центральная идея производительности VFS.

REF-walk — классический режим: на каждый пройденный dentry и mount
берётся ссылка (`dget()`, `mntget()`), предыдущие отпускаются. Это
надёжно: пока держишь ссылку, объект не исчезнет и не станет другим.
Но каждое взятие ссылки — атомарная запись в общую строку кэша.
Если тысяча потоков на 64 процессорах открывают файлы в `/usr/lib`,
все они пишут в счётчики dentry `/`, `usr` и `lib`, и строки кэша с этими
счётчиками непрерывно перебрасываются между процессорами. Поиск,
не делающий ничего, кроме чтения, перестаёт масштабироваться.

RCU-walk (режим `LOOKUP_RCU`, появился в 2.6.38) не пишет в общую память
вообще. Весь поиск идёт внутри одной RCU read-side critical section
(`rcu_read_lock()` в `path_init()`): освобождённые dentry и inode не
отдаются аллокатору, пока секция не закончится, поэтому любой указатель,
прочитанный по дороге, указывает на память, содержащую dentry (пусть и
уже удалённый из кэша). Вместо ссылок поиск запоминает счётчики
последовательности: `d_seq` каждого текущего dentry, `mount_lock` и
`rename_lock` на начало. Изменения, способные сделать результат неверным
(переименование, удаление, монтирование), увеличивают эти счётчики, и
поиск, проверив их, узнаёт, что прочитанное им состояние могло
«порваться».

Что делать, если проверка не прошла или встретилось то, что требует
сна (промах dcache, чтение ACL, `d_revalidate` сетевой файловой
системы, символическая ссылка, текст которой надо прочитать с диска)?
Режим RCU нельзя продолжить — в RCU-секции спать запрещено. Тогда
вызывается `try_to_unlazy()`:

```c
// linux: fs/namei.c
static bool try_to_unlazy(struct nameidata *nd)
{
	struct dentry *parent = nd->path.dentry;

	VFS_BUG_ON(!(nd->flags & LOOKUP_RCU));

	if (unlikely(nd->flags & LOOKUP_CACHED)) {
		drop_links(nd);
		nd->depth = 0;
		goto out1;
	}
	if (unlikely(nd->depth && !legitimize_links(nd)))
		goto out1;
	if (unlikely(!legitimize_path(nd, &nd->path, nd->seq)))
		goto out;
	if (unlikely(!legitimize_root(nd)))
		goto out;
	leave_rcu(nd);
	BUG_ON(nd->inode != parent->d_inode);
	return true;

out1:
	nd->path.mnt = NULL;
	nd->path.dentry = NULL;
out:
	leave_rcu(nd);
	return false;
}
```

«Легитимизация» — попытка задним числом взять ссылки на то, что поиск
сейчас держит без ссылок: текущий `path`, корень, отложенные ссылки на
стеке. `legitimize_path()` берёт ссылку на mount и на dentry (если счётчик
dentry не нулевой — dentry жив) и проверяет, что `d_seq` не изменился с
момента, когда мы его запомнили. Если всё сошлось, состояние поиска
теперь точно такое же, как если бы мы с самого начала шли в REF-walk;
выходим из RCU-секции и продолжаем уже со ссылками. Если нет — поиск
возвращает `ECHILD`, и `do_file_open()` повторяет его целиком в REF-walk.
Флаг `LOOKUP_CACHED` (из `RESOLVE_CACHED`) запрещает переход вовсе:
такой поиск обязан завершиться только по dcache, без сна, или вернуть
`EAGAIN`. Его используют io_uring (интерфейс асинхронного ввода-вывода
через общие с ядром кольцевые очереди, глава 16) и другие асинхронные
интерфейсы: сначала
пробуют открыть файл «быстро» в контексте вызывающего, а если нужно
спать — передают работу пулу потоков.

Даже успешный RCU-walk в конце переходит в REF-walk: открытому файлу нужны
настоящие ссылки на mount и dentry. Это делает `complete_walk()` в
`do_open()`, тем же `try_to_unlazy()`. Но это один переход на весь
поиск, а не по ссылке на каждый компонент.

Цена этого режима — сложность: каждый шаг поиска реализован дважды,
в функциях с суффиксом `_rcu` и без, и каждое место, где ядро меняет
dentry, обязано правильно менять `d_seq`. Выигрыш — поиск, который не
пишет ни в одну общую строку кэша, пока всё находится в dcache.

Измерим стоимость поиска на практике. Программа `walkcost.c` создаёт
цепочку каталогов `d/d/d/...` глубиной 64 и измеряет `access(path, F_OK)`
для путей разной длины. С `F_OK` этот вызов выполняет только поиск
и ничего не проверяет у найденного файла, поэтому время — это почти
чистый path lookup плюс стоимость системного вызова:

```c
{{#include ../../examples/14-vfs/walkcost.c:main}}
```

```text
$ build/walkcost
depth    ns per access()
1        308
2        331
4        388
8        512
16       749
32       1215
64       2224
faccessat(fd of depth 63, "d"): 318
"d/./d/../d/./d/../d": 552
```

Около 300 нс — постоянная часть (вход в ядро, копирование пути,
`path_init()`, выход), и примерно по 30 нс на каждый компонент пути:
хеширование, поиск в хеш-таблице, проверка права `x` и переход. Поиск
от открытого каталога (`faccessat()` с descriptor каталога глубины 63)
стоит столько же, сколько путь из одного компонента: 63 шага сэкономлены.
Компоненты `.` и `..` тоже стоят времени, хотя и не ищутся в хеш-таблице.

Программа намеренно использует `access()`, а не `stat()`. В контейнере, где
выполнялись примеры, работает AppArmor с профилем `docker-default`, и
его функция `apparmor_inode_getattr()` для каждого `stat()` строит
полный путь к файлу, чтобы сверить его с профилем. Стоимость `stat()`
от этого тоже растёт с глубиной, но по другой причине, и измерение
поиска оказалось бы смешано с работой модуля безопасности (о LSM см.
главу 22).

### Монтирование, `..` и ссылки

`step_into()` завершает каждый шаг. В обычном случае — режим RCU,
dentry не «управляемый» (на нём ничего не смонтировано, у него нет
automount) и не символическая ссылка — он просто делает dentry текущим:

```c
// linux: fs/namei.c
static __always_inline const char *step_into(struct nameidata *nd, int flags,
                    struct dentry *dentry)
{
	/*
	 * In the common case we are in rcu-walk and traversing over a non-mounted on
	 * directory (as opposed to e.g., a symlink).
	 *
	 * We can handle that and negative entries with the checks below.
	 */
	if (likely((nd->flags & LOOKUP_RCU) &&
	    !d_managed(dentry) && !d_is_symlink(dentry))) {
		struct inode *inode = dentry->d_inode;
		if (read_seqcount_retry(&dentry->d_seq, nd->next_seq))
			return ERR_PTR(-ECHILD);
		if (unlikely(!inode))
			return ERR_PTR(-ENOENT);
		nd->path.dentry = dentry;
		/* nd->path.mnt is retained on purpose */
		nd->inode = inode;
		nd->seq = nd->next_seq;
		return NULL;
	}
	return step_into_slowpath(nd, flags, dentry);
}
```

Проверяется `d_seq` найденного dentry (не переименовали ли его, пока мы
читали `d_inode`), negative dentry превращается в `ENOENT`, и dentry
становится текущим. Mount не меняется: мы остаёмся в той же файловой
системе. Медленный путь `step_into_slowpath()` сначала вызывает
`handle_mounts()` — если на этот каталог что-то смонтировано, поиск
переходит в корень смонтированной файловой системы (механизм разберём
в разделе о монтировании), — а затем, если dentry оказался символической
ссылкой и её надо проходить, вызывает `pick_link()`.

`pick_link()` получает текст ссылки и решает, откуда продолжать:

```c
// linux: fs/namei.c
	res = READ_ONCE(inode->i_link);
	if (!res) {
		const char * (*get)(struct dentry *, struct inode *,
				struct delayed_call *);
		get = inode->i_op->get_link;
		if (nd->flags & LOOKUP_RCU) {
			res = get(NULL, inode, &last->done);
			if (res == ERR_PTR(-ECHILD) && try_to_unlazy(nd))
				res = get(link->dentry, inode, &last->done);
		} else {
			res = get(link->dentry, inode, &last->done);
		}
		if (!res)
			goto all_done;
		if (IS_ERR(res))
			return res;
	}
	if (*res == '/') {
		error = nd_jump_root(nd);
		if (unlikely(error))
			return ERR_PTR(error);
		while (unlikely(*++res == '/'))
			;
	}
	if (*res)
		return res;
```

Короткие ссылки многие файловые системы хранят прямо в дисковом inode
(у ext4 — короче 60 байтов, в поле, где обычно лежит карта блоков), и VFS
получает текст из `i_link` без вызова функций. Длинные читаются через
`i_op->get_link`; в режиме RCU ему передаётся `NULL` вместо dentry,
и если файловой системе нужно читать диск, она отвечает `ECHILD`, а поиск
переходит в REF-walk. Абсолютная ссылка переносит поиск в корень, и
дальше текст ссылки разбирается тем же `link_path_walk()`.

Перед этим `reserve_stack()` ограничивает число ссылок:

```c
// linux: fs/namei.c
static int reserve_stack(struct nameidata *nd, struct path *link)
{
	if (unlikely(nd->total_link_count++ >= MAXSYMLINKS))
		return -ELOOP;

	if (likely(nd->depth != EMBEDDED_LEVELS))
		return 0;
	if (likely(nd->stack != nd->internal))
		return 0;
	if (likely(nd_alloc_stack(nd)))
		return 0;
	/* ... */
```

`MAXSYMLINKS` = 40 — предел числа ссылок на весь поиск, а не глубины
вложенности. Он же и защита от циклов: ядро не ищет циклы в графе ссылок,
а просто перестаёт идти после сорок первой. Программа `symloop.c`
строит цепочку `l41 → l40 → … → l1 → file` и цикл из двух ссылок:

```c
{{#include ../../examples/14-vfs/symloop.c:main}}
```

```text
$ build/symloop
open(l1): 1 symlinks to follow -> ok
open(l39): 39 symlinks to follow -> ok
open(l40): 40 symlinks to follow -> ok
open(l41): 41 symlinks to follow -> Too many levels of symbolic links
open(loop-a): loop-a -> loop-b -> loop-a ... -> Too many levels of symbolic links
```

Сорок ссылок проходятся, сорок первая даёт `ELOOP`; цикл распознаётся
так же — счётчиком.

Последний из особых случаев — `..`. Казалось бы, это просто `d_parent`,
но есть две границы:

```c
// linux: fs/namei.c
static struct dentry *follow_dotdot(struct nameidata *nd)
{
	struct dentry *parent;

	if (path_equal(&nd->path, &nd->root))
		goto in_root;
	if (unlikely(nd->path.dentry == nd->path.mnt->mnt_root)) {
		struct path path;

		if (!choose_mountpoint(real_mount(nd->path.mnt),
				       &nd->root, &path))
			goto in_root;
		path_put(&nd->path);
		nd->path = path;
		nd->inode = path.dentry->d_inode;
		if (unlikely(nd->flags & LOOKUP_NO_XDEV))
			return ERR_PTR(-EXDEV);
	}
	/* rare case of legitimate dget_parent()... */
	parent = dget_parent(nd->path.dentry);
	if (unlikely(!path_connected(nd->path.mnt, parent))) {
		dput(parent);
		return ERR_PTR(-ENOENT);
	}
	return parent;

in_root:
	if (unlikely(nd->flags & LOOKUP_BENEATH))
		return ERR_PTR(-EXDEV);
	return dget(nd->path.dentry);
}
```

Первая граница — корень процесса: `..` в `nd->root` остаётся на месте
(`/..` — это `/`). Именно так `chroot()` и `RESOLVE_IN_ROOT` не выпускают
поиск наружу. Вторая граница — корень смонтированной файловой системы:
у корня `d_parent` указывает на него самого, и подниматься надо не по
dentry, а по дереву mount — в точку монтирования в родительской файловой
системе (`choose_mountpoint()`), и уже от неё к её родителю. Например,
`/proc/..`: поиск стоит в корне procfs, переходит в dentry `/proc`
корневой файловой системы, и его родитель — `/`. Обычный `d_parent` у
корня procfs указал бы на сам этот корень.

### Последний компонент

Когда `link_path_walk()` вернул родительский каталог и имя последнего
компонента, `open_last_lookups()` решает, что делать с ним:

```c
// linux: fs/namei.c
	/* We _can_ be in RCU mode here */
	dentry = lookup_fast_for_open(nd, open_flag);
	if (IS_ERR(dentry))
		return ERR_CAST(dentry);

	if (likely(dentry))
		goto finish_lookup;

	if (!(open_flag & O_CREAT)) {
		if (WARN_ON_ONCE(nd->flags & LOOKUP_RCU))
			return ERR_PTR(-ECHILD);
	} else {
		if (nd->flags & LOOKUP_RCU) {
			if (!try_to_unlazy(nd))
				return ERR_PTR(-ECHILD);
		}
	}
retry:
	if (open_flag & (O_CREAT | O_TRUNC | O_WRONLY | O_RDWR)) {
		got_write = !mnt_want_write(nd->path.mnt);
		/*
		 * do _not_ fail yet - we might not need that or fail with
		 * a different error; let lookup_open() decide; we'll be
		 * dropping this one anyway.
		 */
	}
	if (open_flag & O_CREAT)
		inode_lock(dir->d_inode);
	else
		inode_lock_shared(dir->d_inode);
	dentry = lookup_open(nd, file, op, got_write, &delegated_inode);
	/* ... */
finish_lookup:
	if (nd->depth)
		put_link(nd);
	res = step_into(nd, WALK_TRAILING, dentry);
	if (unlikely(res))
		nd->flags &= ~(LOOKUP_OPEN|LOOKUP_CREATE|LOOKUP_EXCL);
	return res;
```

Для обычного открытия существующего файла всё как с промежуточными
компонентами: быстрый поиск в dcache и `step_into()` с флагом
`WALK_TRAILING` — для последнего компонента символическая ссылка
проходится, только если был `LOOKUP_FOLLOW` (то есть не было
`O_NOFOLLOW`). Если `step_into()` вернул текст ссылки, функция возвращает
его, и цикл в `path_openat()` повторяет `link_path_walk()` по ссылке.

С `O_CREAT` всё иначе. Проверка «есть ли имя» и создание должны быть
атомарны: если два процесса одновременно делают
`open("f", O_CREAT|O_EXCL)`, файл должен создать ровно один, второй
обязан получить `EEXIST`. Поэтому каталог блокируется `inode_lock()` —
`i_rwsem` на запись, — и под этой блокировкой `lookup_open()` ищет имя
и, если его нет, вызывает `i_op->create` файловой системы (или
`i_op->atomic_open`, если файловая система умеет искать и открывать за
одну операцию, как NFS и FUSE). Перед этим `mnt_want_write()` проверяет,
что mount не только для чтения, и отмечает, что через него идёт запись:
пока такие отметки есть, перемонтировать файловую систему в режим «только
чтение» нельзя.

### `do_open()` и `do_dentry_open()`

Когда dentry найден (или создан), `do_open()` завершает дело:

```c
// linux: fs/namei.c
	if (!(file->f_mode & (FMODE_OPENED | FMODE_CREATED))) {
		error = complete_walk(nd);
		if (error)
			return error;
	}
	/* ... */
	if (open_flag & O_CREAT) {
		if ((open_flag & O_EXCL) && !(file->f_mode & FMODE_CREATED))
			return -EEXIST;
		if (d_is_dir(nd->path.dentry))
			return -EISDIR;
		error = may_create_in_sticky(idmap, nd,
					     d_backing_inode(nd->path.dentry));
		if (unlikely(error))
			return error;
	}
	if ((nd->flags & LOOKUP_DIRECTORY) && !d_can_lookup(nd->path.dentry))
		return -ENOTDIR;

	do_truncate = false;
	acc_mode = op->acc_mode;
	if (file->f_mode & FMODE_CREATED) {
		/* Don't check for write permission, don't truncate */
		open_flag &= ~O_TRUNC;
		acc_mode = 0;
	} else if (d_is_reg(nd->path.dentry) && open_flag & O_TRUNC) {
		error = mnt_want_write(nd->path.mnt);
		if (error)
			return error;
		do_truncate = true;
	}
	error = may_open(idmap, &nd->path, acc_mode, open_flag);
	if (!error && !(file->f_mode & FMODE_OPENED))
		error = vfs_open(&nd->path, file);
	if (!error)
		error = security_file_post_open(file, op->acc_mode);
	if (!error && do_truncate)
		error = handle_truncate(idmap, file);
```

1. `complete_walk()` выводит поиск из режима RCU, беря ссылки на
   найденные mount и dentry.
2. Для `O_CREAT|O_EXCL` файл, который существовал раньше, — `EEXIST`.
   Каталог с `O_CREAT` открыть нельзя. `may_create_in_sticky()` защищает
   от атаки в общих каталогах вроде `/tmp`: когда включены sysctl
   `fs.protected_regular` и `fs.protected_fifos` (в Ubuntu оба включены),
   открытие с `O_CREAT` чужого
   существующего файла в каталоге со sticky-битом запрещено, потому что
   программа, ожидавшая создать свой файл, могла бы писать в подложенный.
3. `LOOKUP_DIRECTORY` (`O_DIRECTORY`) требует каталог.
4. Если файл только что создан этим вызовом, права не проверяются вовсе:
   создатель всегда может открыть свой новый файл в том режиме, который
   просил, даже если права файла (`mode`) этого не допускают, — например,
   `open("f", O_CREAT|O_WRONLY, 0444)` создаёт файл только для чтения и
   возвращает descriptor на запись.
5. `may_open()` — проверка прав на открытие: биты `rwx` и ACL через
   `inode_permission()`, запреты для файлов устройств на mount с `nodev`,
   невозможность писать в каталог, ограничения для файлов с атрибутом
   append-only.
6. `vfs_open()` создаёт настоящий открытый файл, а `handle_truncate()`
   обрезает его при `O_TRUNC`.

`vfs_open()` записывает в `struct file` найденный путь и вызывает
`do_dentry_open()` — функцию, которая наполняет открытый файл:

```c
// linux: fs/open.c
static int do_dentry_open(struct file *f,
			  int (*open)(struct inode *, struct file *))
{
	static const struct file_operations empty_fops = {};
	struct inode *inode = f->f_path.dentry->d_inode;
	int error;

	path_get(&f->f_path);
	f->f_inode = inode;
	f->f_mapping = inode->i_mapping;
	f->f_wb_err = filemap_sample_wb_err(f->f_mapping);
	f->f_sb_err = file_sample_sb_err(f);

	if (unlikely(f->f_flags & O_PATH)) {
		f->f_mode = FMODE_PATH | FMODE_OPENED;
		file_set_fsnotify_mode(f, FMODE_NONOTIFY);
		f->f_op = &empty_fops;
		return 0;
	}

	if ((f->f_mode & (FMODE_READ | FMODE_WRITE)) == FMODE_READ) {
		i_readcount_inc(inode);
	} else if (f->f_mode & FMODE_WRITE && !special_file(inode->i_mode)) {
		error = file_get_write_access(f);
		if (unlikely(error))
			goto cleanup_file;
		f->f_mode |= FMODE_WRITER;
	}

	/* POSIX.1-2008/SUSv4 Section XSI 2.9.7 */
	if (S_ISREG(inode->i_mode) || S_ISDIR(inode->i_mode))
		f->f_mode |= FMODE_ATOMIC_POS;

	f->f_op = fops_get(inode->i_fop);
	if (WARN_ON(!f->f_op)) {
		error = -ENODEV;
		goto cleanup_all;
	}

	error = security_file_open(f);
	if (unlikely(error))
		goto cleanup_all;
	/* ... */
	/* normally all 3 are set; ->open() can clear them if needed */
	f->f_mode |= FMODE_LSEEK | FMODE_PREAD | FMODE_PWRITE;
	if (!open)
		open = f->f_op->open;
	if (open) {
		error = open(inode, f);
		if (error)
			goto cleanup_all;
	}
	f->f_mode |= FMODE_OPENED;
	if ((f->f_mode & FMODE_READ) &&
	     likely(f->f_op->read || f->f_op->read_iter))
		f->f_mode |= FMODE_CAN_READ;
	if ((f->f_mode & FMODE_WRITE) &&
	     likely(f->f_op->write || f->f_op->write_iter))
		f->f_mode |= FMODE_CAN_WRITE;
	if ((f->f_mode & FMODE_LSEEK) && !f->f_op->llseek)
		f->f_mode &= ~FMODE_LSEEK;
	if (f->f_mapping->a_ops && f->f_mapping->a_ops->direct_IO)
		f->f_mode |= FMODE_CAN_ODIRECT;

	f->f_flags &= ~(O_CREAT | O_EXCL | O_NOCTTY | O_TRUNC);
	f->f_iocb_flags = iocb_flags(f);

	file_ra_state_init(&f->f_ra, f->f_mapping->host->i_mapping);
```

Разберём по группам.

- `path_get()` берёт ссылки на mount и dentry: теперь их держит открытый
  файл. Заполняются `f_inode` и `f_mapping`, снимаются текущие значения
  счётчиков ошибок writeback — с этого момента `fsync()` будет сообщать
  только об ошибках, случившихся после открытия.
- `O_PATH` заканчивается сразу: файлу ставится режим `FMODE_PATH`
  и пустая таблица операций. Такой descriptor можно использовать как
  `dfd` в `*at()`-вызовах, для `fstat()`, `fchdir()`, передавать через
  сокет, но не для чтения и записи, — и открыть его можно, не имея прав
  на чтение файла.
- Открытие на запись увеличивает `i_writecount` (`file_get_write_access()`);
  если он отрицательный (файл исполняется), — `ETXTBSY`. Открытие только
  на чтение увеличивает `i_readcount`.
- `FMODE_ATOMIC_POS` ставится обычным файлам и каталогам: для них POSIX
  требует, чтобы `read()` и `write()` атомарно обновляли позицию. Этот
  флаг включит блокировку `f_pos_lock` в `read()`, когда файл разделён.
- `f_op = fops_get(inode->i_fop)` — таблица операций берётся из inode,
  а `fops_get()` увеличивает счётчик ссылок модуля, которому таблица
  принадлежит, чтобы модуль нельзя было выгрузить, пока файл открыт.
- `security_file_open()` — проверка модулей безопасности (SELinux,
  AppArmor).
- Вызывается `f_op->open` — функция файловой системы или драйвера.
  Для символьного устройства это `chrdev_open()`, которая подменит
  `f_op` на таблицу драйвера и вызовет уже его `open`.
- По фактическому содержимому таблицы ставятся флаги возможностей:
  `FMODE_CAN_READ`, если есть `read` или `read_iter`; `FMODE_CAN_WRITE`;
  `FMODE_LSEEK` снимается, если нет `llseek`; `FMODE_CAN_ODIRECT`, если
  адресное пространство умеет `direct_IO`. Дальше `read()` проверяет эти
  флаги и не заглядывает в таблицу.
- Флаги, имеющие смысл только в момент открытия (`O_CREAT`, `O_EXCL`,
  `O_NOCTTY`, `O_TRUNC`), стираются из `f_flags`; `fcntl(F_GETFL)` их не
  покажет. Инициализируется состояние readahead.

После `do_open()` управление возвращается в `do_sys_openat2()`,
и `fd_install()` записывает готовый `struct file` в зарезервированную
ячейку:

```c
// linux: fs/file.c
void fd_install(unsigned int fd, struct file *file)
{
	struct files_struct *files = current->files;
	struct fdtable *fdt;

	if (WARN_ON_ONCE(unlikely(file->f_mode & FMODE_BACKING)))
		return;

	rcu_read_lock_sched();
	if (unlikely(files->resize_in_progress)) {
		rcu_read_unlock_sched();
		fd_install_slowpath(fd, file);
		return;
	}
	/* coupled with smp_wmb() in expand_fdtable() */
	smp_rmb();
	fdt = rcu_dereference_sched(files->fdt);
	VFS_BUG_ON(rcu_access_pointer(fdt->fd[fd]) != NULL);
	rcu_assign_pointer(fdt->fd[fd], file);
	rcu_read_unlock_sched();
}
```

Запись в ячейку делается без `file_lock`: ячейка уже зарезервирована
за нами, и никто другой в неё писать не будет. Единственная опасность —
параллельное расширение таблицы: если другой поток прямо сейчас копирует
массив в новую таблицу, наша запись в старую потеряется. Поэтому при
`resize_in_progress` запись идёт медленным путём под блокировкой,
а барьеры `smp_rmb()`/`smp_wmb()` (см. главу 12) гарантируют, что мы
увидим либо флаг, либо уже новую таблицу. `rcu_assign_pointer()` делает
запись видимой для читателей без блокировок (`__fget_files_rcu()`) только
после того, как все поля `struct file` записаны. С этого момента номер
работает, и он возвращается в user space как результат `openat()`.

## Управление поиском: `openat2()`

### Зачем программе ограничивать поиск

Path lookup следует за символическими ссылками, переходит через точки
монтирования и поднимается по `..`, и для обычной программы это правильно.
Но есть программы, которые открывают файлы по путям, пришедшим от
недоверенной стороны: веб-сервер отдаёт файлы из каталога сайта,
архиватор распаковывает файлы с именами из архива, среда выполнения
контейнеров открывает пути внутри файловой системы контейнера. Для них
каждая из этих возможностей — дыра. Имя `../../etc/shadow` в архиве,
символическая ссылка `www/data → /etc`, подложенная пользователем,
`/proc/self/root` внутри контейнера, ведущая в чужой корень, — всё это
реальные классы уязвимостей. Проверить путь в user space заранее
нельзя: между проверкой и открытием его можно подменить (гонка
time-of-check/time-of-use).

Вызов `openat2(dfd, path, &how, size)`, появившийся в ядре 5.6, переносит
эти ограничения в сам path lookup. Структура `struct open_how` содержит
флаги открытия, режим и поле `resolve` с флагами `RESOLVE_*`, которые
`build_open_flags()` превращает во флаги поиска `LOOKUP_*` (мы видели
это преобразование выше). Ядро проверяет ограничения на каждом шаге
поиска, поэтому гонки нет. Структура расширяемая: её размер передаётся
четвёртым аргументом, и `copy_struct_from_user()` принимает и старые,
меньшие версии структуры, и новые, если их лишние поля нулевые.

### Флаги `RESOLVE_*` на практике

Программа `resolve.c` пробует каждый флаг на подготовленном каталоге
с файлом `file` и ссылкой `link → file`:

```c
{{#include ../../examples/14-vfs/resolve.c:main}}
```

```text
$ build/resolve
RESOLVE_CACHED, cold missing name  missing-168903             -> Resource temporarily unavailable
RESOLVE_CACHED, after one stat()   missing-168903             -> No such file or directory
RESOLVE_CACHED, existing file      file                       -> ok
no flags                           link                       -> ok
RESOLVE_NO_SYMLINKS                link                       -> Too many levels of symbolic links
no flags, magic link               /proc/self/fd/4            -> ok
RESOLVE_NO_MAGICLINKS              /proc/self/fd/4            -> Too many levels of symbolic links
no flags                           ../resolve.d/file          -> ok
RESOLVE_BENEATH                    ../resolve.d/file          -> Invalid cross-device link
RESOLVE_BENEATH, absolute          /etc/hostname              -> Invalid cross-device link
RESOLVE_IN_ROOT, absolute          /etc/hostname              -> No such file or directory
RESOLVE_IN_ROOT, absolute          /file                      -> ok
RESOLVE_IN_ROOT, escape by ..      ../../../file              -> ok
no flags                           /proc/self/status          -> ok
RESOLVE_NO_XDEV                    /proc/self/status          -> Invalid cross-device link
```

Разберём строки группами.

**`RESOLVE_CACHED`** — поиск только по dcache. Первая строка — самая
наглядная демонстрация negative dentry, какую можно получить без прав
root. Имени `missing-<pid>` никто никогда не искал, в dcache его нет,
чтобы ответить, надо спросить ext4, а это `try_to_unlazy()`, который при
`LOOKUP_CACHED` запрещён, — и вызов возвращает `EAGAIN`. Затем программа
делает один обычный `fstatat()` того же имени: он проходит до ext4,
получает «нет такого» и оставляет negative dentry. Повторный
`RESOLVE_CACHED` теперь получает ответ из кэша — `ENOENT`, без похода
в файловую систему. Существующий файл, созданный только что, тоже в
кэше, и открывается. Этот флаг сделан для io_uring: попытаться открыть
файл немедленно и, только если нужно ждать диска, отправить операцию
в пул потоков.

**`RESOLVE_NO_SYMLINKS`** запрещает любые символические ссылки на всём
пути (`ELOOP`); `O_NOFOLLOW` запрещал только последнюю.
**`RESOLVE_NO_MAGICLINKS`** запрещает «магические» ссылки procfs:
`/proc/PID/fd/N`, `/proc/PID/exe`, `/proc/PID/root`, `/proc/PID/cwd`.
Это не обычные символические ссылки с текстом: их `get_link` не
возвращает путь, а вызывает `nd_jump_link()`, который напрямую
подставляет в `nd->path` пару (mount, dentry) из открытого файла или
процесса. Поэтому `/proc/self/fd/4` открывается, даже если файл удалён
или лежит вне корня процесса, и поэтому такие ссылки опасны для
контейнерных сред: через `/proc/PID/root` чужого процесса можно попасть
в его корень. `nd_jump_link()` проверяет флаги прямо в начале:

```c
// linux: fs/namei.c
int nd_jump_link(const struct path *path)
{
	int error = -ELOOP;
	struct nameidata *nd = current->nameidata;

	if (unlikely(nd->flags & LOOKUP_NO_MAGICLINKS))
		goto err;

	error = -EXDEV;
	if (unlikely(nd->flags & LOOKUP_NO_XDEV)) {
		if (nd->path.mnt != path->mnt)
			goto err;
	}
	/* Not currently safe for scoped-lookups. */
	if (unlikely(nd->flags & LOOKUP_IS_SCOPED))
		goto err;

	path_put(&nd->path);
	nd->path = *path;
	nd->inode = nd->path.dentry->d_inode;
	nd->state |= ND_JUMPED;
	return 0;
	/* ... */
```

Обратим внимание на `nd->path = *path`: магическая ссылка заменяет
текущую позицию поиска целиком, а не продолжает разбор строки.

**`RESOLVE_BENEATH`** требует, чтобы результат лежал внутри `dfd`, и
отвергает с `EXDEV` любую попытку выйти: абсолютный путь, `..` выше
стартового каталога, абсолютную символическую ссылку. Отказ происходит,
даже если путь в итоге вернулся бы внутрь (`../resolve.d/file`): ядро не
пытается вычислить, куда приведёт путь, а запрещает сам шаг наружу —
в `follow_dotdot()` выше это ветка `in_root` с `LOOKUP_BENEATH`.
**`RESOLVE_IN_ROOT`** вместо отказа делает `dfd` корнем поиска, как
`chroot()` только для одного вызова: абсолютный путь `/etc/hostname`
ищется внутри каталога (и не находится), `/file` находит наш файл,
а `../../../file` упирается в корень и остаётся в нём. Это ровно то,
что нужно среде контейнеров для путей внутри образа.

**`RESOLVE_NO_XDEV`** запрещает пересекать точки монтирования:
`/proc/self/status` лежит в procfs, смонтированной на `/proc`, и поиск,
стартовавший в корневой файловой системе, останавливается с `EXDEV`.

## Чтение и запись

### `ksys_read()`: номер, позиция, блокировка

Открытый файл получен, теперь из него читают. Системный вызов `read()`
устроен тонко, и вся его тонкость — в обращении с позицией:

```c
// linux: fs/read_write.c
/* file_ppos returns &file->f_pos or NULL if file is stream */
static inline loff_t *file_ppos(struct file *file)
{
	return file->f_mode & FMODE_STREAM ? NULL : &file->f_pos;
}

ssize_t ksys_read(unsigned int fd, char __user *buf, size_t count)
{
	CLASS(fd_pos, f)(fd);
	ssize_t ret = -EBADF;

	if (!fd_empty(f)) {
		loff_t pos, *ppos = file_ppos(fd_file(f));
		if (ppos) {
			pos = *ppos;
			ppos = &pos;
		}
		ret = vfs_read(fd_file(f), buf, count, ppos);
		if (ret >= 0 && ppos)
			fd_file(f)->f_pos = pos;
	}
	return ret;
}

SYSCALL_DEFINE3(read, unsigned int, fd, char __user *, buf, size_t, count)
{
	return ksys_read(fd, buf, count);
}
```

1. `CLASS(fd_pos, f)(fd)` — получение `struct file` по номеру через
   `fdget_pos()` с автоматическим `fdput_pos()` в конце. Это тот же поиск
   в таблице, что мы разобрали, плюс, возможно, блокировка позиции.
2. `file_ppos()`: у потоковых файлов (`FMODE_STREAM` — pipe, FIFO,
   сокеты: их открытие вызывает `stream_open()`) позиции нет вовсе, и `vfs_read()` получает `NULL`. У
   остальных — указатель на `f_pos`.
3. Позиция копируется в локальную переменную `pos`, чтение работает с
   копией, и только при успехе новая позиция записывается обратно. Если
   чтение вернуло ошибку, позиция не меняется.

Шаг 3 без блокировки не атомарен: два потока с общим `struct file`
могут прочитать одну и ту же `f_pos`, прочитать одни и те же байты и оба
записать одну новую позицию. POSIX требует, чтобы этого не было для
обычных файлов и каталогов. Здесь нужен флаг `FMODE_ATOMIC_POS`,
который `do_dentry_open()` ставит обычным файлам и каталогам:

```c
// linux: fs/file.c
static inline bool file_needs_f_pos_lock(struct file *file)
{
	if (!(file->f_mode & FMODE_ATOMIC_POS))
		return false;
	if (__file_ref_read_raw(&file->f_ref) != FILE_REF_ONEREF)
		return true;
	if (file->f_op->iterate_shared)
		return true;
	return false;
}
/* ... */
struct fd fdget_pos(unsigned int fd)
{
	struct fd f = fdget(fd);
	struct file *file = fd_file(f);

	if (likely(file) && file_needs_f_pos_lock(file)) {
		f.word |= FDPUT_POS_UNLOCK;
		mutex_lock(&file->f_pos_lock);
	}
	return f;
}
```

Блокировка `f_pos_lock` берётся, только если без неё возможна гонка:
у файла `FMODE_ATOMIC_POS`, и на `struct file` больше одной ссылки (её
держит ещё одна ячейка, другой процесс или поток, взявший ссылку
в `fdget()`). Однопоточная программа со своим файлом не платит за mutex
ничего. Каталоги блокируются всегда: позиция каталога — это курсор
внутри файловой системы, и гонка на нём — уже не нарушение POSIX, а
повреждение состояния. Флаг `FDPUT_POS_UNLOCK` в `struct fd` говорит
`fdput_pos()`, что mutex надо отпустить.

### `vfs_read()`: проверки и выбор метода

```c
// linux: fs/read_write.c
ssize_t vfs_read(struct file *file, char __user *buf, size_t count, loff_t *pos)
{
	ssize_t ret;

	if (!(file->f_mode & FMODE_READ))
		return -EBADF;
	if (!(file->f_mode & FMODE_CAN_READ))
		return -EINVAL;
	if (unlikely(!access_ok(buf, count)))
		return -EFAULT;

	ret = rw_verify_area(READ, file, pos, count);
	if (ret)
		return ret;
	if (count > MAX_RW_COUNT)
		count =  MAX_RW_COUNT;

	if (file->f_op->read)
		ret = file->f_op->read(file, buf, count, pos);
	else if (file->f_op->read_iter)
		ret = new_sync_read(file, buf, count, pos);
	else
		ret = -EINVAL;
	if (ret > 0) {
		fsnotify_access(file);
		add_rchar(current, ret);
	}
	inc_syscr(current);
	return ret;
}
```

Это вся работа VFS по чтению, и в ней видно, как используются флаги,
вычисленные при открытии.

- Файл, открытый без права чтения, — `EBADF`. Именно `EBADF`, а не
  `EACCES`: с точки зрения POSIX такой descriptor «не годится для
  чтения». Права доступа к файлу здесь не проверяются вовсе — их
  проверил `open()`. Это важное свойство UNIX: права проверяются один раз,
  при открытии, а дальше descriptor — это мандат. Если после `open()`
  у файла отобрать права (`chmod 000`), уже открытый descriptor
  продолжит работать.
- Нет функций чтения в таблице — `EINVAL`.
- `access_ok()` проверяет, что буфер целиком лежит в user space части
  адресного пространства (а не в адресах ядра). Отображён ли он
  в действительности, узнается позже, при копировании: ошибка page fault
  на этом этапе превратится в `EFAULT` или в короткое чтение.
- `rw_verify_area()` проверяет, что позиция и длина не переполняют
  `loff_t`, и вызывает модули безопасности и fanotify (у которого есть
  события «разрешить доступ к этому диапазону», используемые антивирусами
  и иерархическими хранилищами).
- Один вызов читает не больше `MAX_RW_COUNT` = `INT_MAX & PAGE_MASK`
  (2 ГиБ без одной страницы): так ни одна файловая система не увидит
  длину, не помещающуюся в `int`. Программа, запросившая больше, получит
  короткое чтение — именно поэтому корректный код всегда читает в цикле.
- Вызов метода: `read`, если он есть, иначе `read_iter` через
  `new_sync_read()`.
- `fsnotify_access()` — событие `IN_ACCESS` для inotify; `add_rchar()` и
  `inc_syscr()` — счётчики ввода-вывода задачи, видимые в
  `/proc/PID/io` как `rchar` и `syscr`. Заметим, что `syscr` растёт при
  каждом вызове, даже неудачном, а `rchar` — только на число реально
  прочитанных байтов.

Запись устроена симметрично. `ksys_write()` повторяет `ksys_read()`
строка в строку: тот же `CLASS(fd_pos, f)`, та же локальная копия позиции,
то же обновление `f_pos` только при успехе. Отличия собраны в
`vfs_write()`:

```c
// linux: fs/read_write.c
ssize_t vfs_write(struct file *file, const char __user *buf, size_t count, loff_t *pos)
{
	ssize_t ret;

	if (!(file->f_mode & FMODE_WRITE))
		return -EBADF;
	if (!(file->f_mode & FMODE_CAN_WRITE))
		return -EINVAL;
	if (unlikely(!access_ok(buf, count)))
		return -EFAULT;

	ret = rw_verify_area(WRITE, file, pos, count);
	if (ret)
		return ret;
	if (count > MAX_RW_COUNT)
		count =  MAX_RW_COUNT;
	file_start_write(file);
	if (file->f_op->write)
		ret = file->f_op->write(file, buf, count, pos);
	else if (file->f_op->write_iter)
		ret = new_sync_write(file, buf, count, pos);
	else
		ret = -EINVAL;
	if (ret > 0) {
		fsnotify_modify(file);
		add_wchar(current, ret);
	}
	inc_syscw(current);
	file_end_write(file);
	return ret;
}
```

Проверки те же, только по флагам записи: `FMODE_WRITE` (иначе `EBADF`)
и `FMODE_CAN_WRITE` (иначе `EINVAL`). Новое — пара
`file_start_write()`/`file_end_write()` вокруг вызова метода. Для
обычного файла `file_start_write()` вызывает `sb_start_write()`: это
отметка в per-CPU счётчике суперблока «через этот экземпляр сейчас идёт
запись». Её смысл раскрывается при заморозке файловой системы
(`fsfreeze`, снимки LVM): `freeze_super()` запрещает новые отметки и ждёт,
пока счётчик опустится до нуля, после чего на диске гарантированно
согласованное состояние. Запись, начатая во время заморозки, спит
в `sb_start_write()` до разморозки. Для pipe, сокетов и устройств
заморозка не имеет смысла, и функция ничего не делает.

Успешная запись порождает событие `IN_MODIFY` (`fsnotify_modify()`) и
увеличивает счётчик `wchar`; `syscw` растёт при каждом вызове. Адаптер
`new_sync_write()` для файлов, у которых есть только `write_iter`,
устроен так же, как `new_sync_read()`, только итератор помечен
`ITER_SOURCE`: данные из него читают, а не пишут в него.

Проверим эти правила программой `rwpath.c`:

```c
{{#include ../../examples/14-vfs/rwpath.c:main}}
```

```text
$ build/rwpath
counters (vfs_read: inc_syscr always, add_rchar if ret > 0)
10 x read(/dev/zero, 100)    syscr +11  rchar +1093
10 x read(/dev/null, 100)    syscr +11  rchar +94
checks before the file system is called
O_WRONLY file                read() -> Bad file descriptor
O_PATH file                  read() -> Bad file descriptor
directory                    read() -> Is a directory
position: f_pos, pread() and streams
pread(file, 1, offset 100)   f_pos still 0
lseek(pipe)                  Illegal seek
pread(pipe)                  Illegal seek
```

Десять чтений `/dev/zero` по 100 байтов дали `syscr` +11 и `rchar`
+1093: десять наших вызовов плюс один `read()` самого `/proc/self/io`,
который вернул 93 байта текста. Десять чтений `/dev/null` тоже
посчитаны в `syscr`, но `read_null()` возвращает 0, и `rchar` вырос
только на чтение `/proc/self/io`. Descriptor, открытый на запись, и
descriptor `O_PATH` дают `EBADF`, но по разным причинам: первый
отсеивается проверкой `FMODE_READ` в `vfs_read()`, второй — ещё раньше,
в `fdget()`, маской `FMODE_PATH`. Каталог открывается на чтение
(для `getdents64()`), но его `read` — общая функция `generic_read_dir()`,
которая всегда возвращает `EISDIR`. `pread()` читает с указанного
смещения, не трогая `f_pos`: он передаёт в `vfs_read()` указатель на свою
переменную и не берёт `f_pos_lock`. Для pipe `stream_open()` при
создании снял `FMODE_LSEEK` и `FMODE_PREAD`, и оба вызова получают
`ESPIPE`.

### `read` против `read_iter`

В таблице операций два вида чтения, и это след эволюции интерфейса.
`read(file, buf, count, ppos)` — исходный: один буфер user space, одна
позиция. Его хватало для `read()`, но не для `readv()` (несколько
буферов), не для асинхронного ввода-вывода (aio, io_uring), не для
`splice()` (данные идут в pipe, а не в память процесса) и не для чтения
в буфер ядра. Под каждый случай нужна была бы своя функция.

`read_iter(kiocb, iter)` объединяет их. Две структуры разделяют вопросы
«откуда и как» и «куда»:

```c
// linux: include/linux/fs.h
struct kiocb {
	struct file		*ki_filp;
	loff_t			ki_pos;
	void (*ki_complete)(struct kiocb *iocb, long ret);
	void			*private;
	int			ki_flags;
	u16			ki_ioprio; /* See linux/ioprio.h */
	u8			ki_write_stream;
	/* ... */
```

`struct kiocb` (kernel I/O control block) описывает операцию: файл,
позицию, флаги (`IOCB_DIRECT`, `IOCB_APPEND`, `IOCB_NOWAIT`, `IOCB_DSYNC`…)
и функцию завершения `ki_complete` для асинхронного случая; если её нет,
операция синхронная. `struct iov_iter` описывает память, куда класть
данные, и умеет быть разного типа: `ITER_UBUF` — один буфер user space,
`ITER_IOVEC` — массив буферов user space для `readv()`, `ITER_KVEC` —
буферы ядра, `ITER_BVEC` — страницы, `ITER_FOLIOQ` и другие. Файловая
система пишет данные через `copy_to_iter()` и не знает, какого типа
итератор ей дали. Одна функция `read_iter` обслуживает `read()`,
`readv()`, `preadv2()`, io_uring, `splice()` и чтение файлов ядром.

Обычный `read()` по файлу, у которого есть только `read_iter`,
адаптирует `new_sync_read()`:

```c
// linux: fs/read_write.c
static ssize_t new_sync_read(struct file *filp, char __user *buf, size_t len, loff_t *ppos)
{
	struct kiocb kiocb;
	struct iov_iter iter;
	ssize_t ret;

	init_sync_kiocb(&kiocb, filp);
	kiocb.ki_pos = (ppos ? *ppos : 0);
	iov_iter_ubuf(&iter, ITER_DEST, buf, len);

	ret = filp->f_op->read_iter(&kiocb, &iter);
	BUG_ON(ret == -EIOCBQUEUED);
	if (ppos)
		*ppos = kiocb.ki_pos;
	return ret;
}
```

`kiocb` создаётся на стеке синхронным (`init_sync_kiocb()` берёт
флаги из `f_flags` файла — те самые `f_iocb_flags`, вычисленные при
открытии), итератор — из одного буфера user space. Результат
`EIOCBQUEUED` («операция поставлена в очередь, результат придёт позже»)
для синхронного kiocb невозможен, отсюда `BUG_ON`. Новые файловые системы
и драйверы реализуют только `read_iter`/`write_iter`; `read`/`write`
остались у старого кода и у простых устройств вроде `/dev/null`, где
обёртка была бы дороже самой операции.

### Где кончается VFS

Вызов `f_op->read_iter` — граница. Дальше работает код конкретной
файловой системы, и у ext4 он такой:

```c
// linux: fs/ext4/file.c
static ssize_t ext4_file_read_iter(struct kiocb *iocb, struct iov_iter *to)
{
	struct inode *inode = file_inode(iocb->ki_filp);

	if (unlikely(ext4_forced_shutdown(inode->i_sb)))
		return -EIO;

	if (!iov_iter_count(to))
		return 0; /* skip atime */

#ifdef CONFIG_FS_DAX
	if (IS_DAX(inode))
		return ext4_dax_read_iter(iocb, to);
#endif
	if (iocb->ki_flags & IOCB_DIRECT)
		return ext4_dio_read_iter(iocb, to);

	return generic_file_read_iter(iocb, to);
}
```

ext4 разбирает три случая: DAX (файл на постоянной памяти, читается
прямо без page cache), `O_DIRECT` (чтение с диска в буфер процесса в
обход кэша, глава 16) и обычный случай — общая функция
`generic_file_read_iter()`, которая вызывает `filemap_read()`: поиск
folio в page cache, readahead, копирование в итератор. Этот путь подробно
разобран в главе 11. Получается многослойная схема: системный вызов →
VFS (`ksys_read()`, `vfs_read()`) → файловая система (`ext4_file_read_iter()`)
→ снова общий код (`filemap_read()`), который при промахе кэша зовёт
файловую систему через `a_ops->read_folio` или `readahead`, чтобы узнать,
в каких блоках диска лежат данные, → блочный уровень (глава 17).
Общий код и код файловой системы чередуются, и VFS — это не один слой,
а набор библиотек, которыми файловые системы пользуются по своему
выбору.

С записью так же, но в `generic_file_write_iter()` видно ещё одно
важное свойство:

```c
// linux: mm/filemap.c
ssize_t generic_file_write_iter(struct kiocb *iocb, struct iov_iter *from)
{
	struct file *file = iocb->ki_filp;
	struct inode *inode = file->f_mapping->host;
	ssize_t ret;

	inode_lock(inode);
	ret = generic_write_checks(iocb, from);
	if (ret > 0)
		ret = __generic_file_write_iter(iocb, from);
	inode_unlock(inode);

	if (ret > 0)
		ret = generic_write_sync(iocb, ret);
	return ret;
}
```

Запись выполняется под `i_rwsem` inode, а `generic_write_checks()`
внутри этой блокировки для `O_APPEND` выставляет позицию на текущий
конец файла (`iocb->ki_pos = i_size_read(inode)`). Поэтому запись
с `O_APPEND` атомарна относительно других таких же записей: два процесса,
каждый со своим `open(O_APPEND)`, никогда не затрут данные друг друга,
даже если у них разные `struct file` с разными позициями. Без `O_APPEND`
два процесса с независимыми `open()` будут писать каждый со своей
позиции и перезаписывать друг друга, — в этом и разница между
`>>` в shell и двумя программами, открывшими один лог. После записи
`generic_write_sync()` для `O_SYNC`/`O_DSYNC` сразу сбрасывает данные
на диск, иначе их запишет writeback (глава 11).

Для символьных устройств и псевдофайлов граница проходит ещё раньше:
`f_op` открытого файла — это таблица драйвера, и `vfs_read()` вызывает
прямо его функцию. Для `/dev/null` это `read_null()`, возвращающая 0;
для файла в `/proc` — функции `seq_file`, которые формируют текст
в момент чтения; для pipe — `anon_pipe_read()` из главы 13.

## Монтирование

### Дерево mount

Каждая файловая система — это своё дерево dentry с корнем `s_root`. Процесс
же видит одно дерево каталогов, собранное из многих файловых систем:
корень на одной, `/proc` на procfs, `/dev` на tmpfs, `/home` на другом
разделе. Склейку выполняют объекты mount. Mount — это подключение
(под)дерева одной файловой системы в определённую точку дерева другой.
В ядре он описан двумя вложенными структурами. Публичная часть, которую
видят файловые системы:

```c
// linux: include/linux/mount.h
struct vfsmount {
	struct dentry *mnt_root;	/* root of the mounted tree */
	struct super_block *mnt_sb;	/* pointer to superblock */
	int mnt_flags;
	struct mnt_idmap *mnt_idmap;
} __randomize_layout;
```

И полная структура, в которую она встроена и которая доступна только
коду монтирования (`fs/mount.h` лежит не в `include/`, а рядом с кодом):

```c
// linux: fs/mount.h
struct mount {
	struct hlist_node mnt_hash;
	struct mount *mnt_parent;
	struct dentry *mnt_mountpoint;
	struct vfsmount mnt;
	/* ... */
	struct list_head mnt_mounts;	/* list of children, anchored here */
	struct list_head mnt_child;	/* and going through their mnt_child */
	/* ... */
	const char *mnt_devname;	/* Name of device e.g. /dev/dsk/hda1 */
	/* ... */
	struct list_head mnt_share;	/* circular list of shared mounts */
	struct hlist_head mnt_slave_list;/* list of slave mounts */
	struct hlist_node mnt_slave;	/* slave list entry */
	struct mount *mnt_master;	/* slave is on master->mnt_slave_list */
	/* ... */
	struct mnt_namespace *mnt_ns;
	struct mountpoint *mnt_mp;	/* where is it mounted */
	/* ... */
	int mnt_id;			/* mount identifier, reused */
	u64 mnt_id_unique;		/* mount ID unique until reboot */
	int mnt_group_id;		/* peer group identifier */
	/* ... */
	struct mount *overmount;	/* mounted on ->mnt_root */
} __randomize_layout;
```

Поля отвечают на три вопроса.

**Что смонтировано.** `mnt.mnt_sb` — суперблок, `mnt.mnt_root` — dentry
внутри этой файловой системы, который становится корнем подключённого
поддерева. Обычно это `s_root`, но может быть любой каталог (так
устроен bind mount). `mnt.mnt_flags` — флаги этого конкретного
подключения: `MNT_READONLY`, `MNT_NOSUID`, `MNT_NODEV`, `MNT_NOEXEC`,
`MNT_NOATIME` и другие. `mnt_idmap` — отображение идентификаторов
владельцев для idmapped mounts: один и тот же суперблок может показывать
файлы с разными владельцами через разные mount (так контейнеры с user
namespace видят свои файлы, см. главу 23). `mnt_devname` — строка
источника для `/proc/mounts`.

**Куда смонтировано.** `mnt_parent` — mount, в дерево которого
подключён этот; `mnt_mountpoint` — dentry в файловой системе родителя,
на месте которого он подключён; `mnt_mp` — объект `struct mountpoint`
для этого dentry (на одном dentry может висеть несколько mount, и все они
связаны через него). `mnt_mounts` и `mnt_child` — список детей. Корень
дерева — mount, у которого `mnt_parent` указывает на самого себя.

**Кому принадлежит.** `mnt_ns` — mount namespace, в дереве которого
находится mount; `mnt_id` — короткий номер (переиспользуется после
размонтирования, его показывает `mountinfo`), `mnt_id_unique` — 64-битный,
не повторяющийся до перезагрузки. Поля `mnt_share`, `mnt_slave_list`,
`mnt_master`, `mnt_group_id` описывают propagation, о ней ниже.

Позиция в дереве каталогов процесса однозначно задаётся парой
(mount, dentry) — `struct path`. Один и тот же dentry может быть виден
в нескольких местах дерева (через несколько mount одного суперблока),
поэтому одного dentry недостаточно. Именно `struct path` хранят
`fs_struct` (корень и текущий каталог), `struct file` (`f_path`)
и `nameidata`.

Программа `mntinfo.c` перечисляет все mount текущего mount namespace
вызовами `listmount()` и `statmount()`, появившимися в 6.8, и показывает,
какой mount содержит заданный путь, через `statx()` с `STATX_MNT_ID_UNIQUE`:

```c
{{#include ../../examples/14-vfs/mntinfo.c:main}}
```

```text
$ build/mntinfo
id    par   dev      type     propag   mnt_flags  mount point
5923  5817    0:115  overlay  private  rw         /
5925  5923    0:132  proc     private  rw         /proc
5926  5923    0:133  tmpfs    private  rw         /dev
5927  5926    0:134  devpts   private  rw         /dev/pts
5928  5923    0:135  sysfs    private  ro         /sys
5929  5928    0:30   cgroup2  private  ro         /sys/fs/cgroup
5930  5926    0:130  mqueue   private  rw         /dev/mqueue
5931  5926    0:147  tmpfs    private  rw         /dev/shm
5932  5923  259:2    ext4     private  rw         /etc/hostname
5933  5923  259:2    ext4     private  rw         /etc/hosts
5934  5923  259:2    ext4     private  rw         /etc/resolv.conf
5935  5923  259:2    ext4     private  rw         /home/claudeuser/workspace
5818  5926    0:134  devpts   private  rw         /dev/console
5819  5925    0:132  proc     private  ro         /proc/bus
5820  5925    0:132  proc     private  ro         /proc/fs
5821  5925    0:132  proc     private  ro         /proc/irq
5822  5925    0:132  proc     private  ro         /proc/sys
5823  5925    0:132  proc     private  ro         /proc/sysrq-trigger
5824  5925    0:148  tmpfs    private  ro         /proc/acpi
...
5833  5928    0:148  tmpfs    private  ro         /sys/firmware
$ build/mntinfo /proc/self/status /dev/shm/
id    par   dev      type     propag   mnt_flags  mount point
/proc/self/status:
5925  5923    0:132  proc     private  rw         /proc
/dev/shm/:
5931  5926    0:147  tmpfs    private  rw         /dev/shm
```

Это дерево контейнера, и в нём видно всё, о чём шла речь. Корень —
overlayfs; его родитель 5817 находится за пределами того, что видно
процессу (это корень исходного дерева, из которого контейнер выделен
`pivot_root()`). `/proc` — procfs (суперблок `0:132`), смонтированная
на корень, `/dev/pts` — devpts, смонтированная на tmpfs `/dev`. Четыре
каталога внутри `/proc` — `bus`, `fs`, `irq`, `sys` — и файл
`sysrq-trigger` подключены повторно из того же суперблока `0:132`, но с флагом «только
чтение»: среда контейнеров так запрещает запись в `/proc/sys`, не трогая
остальной `/proc`. Файлы `/etc/hostname`, `/etc/hosts`, `/etc/resolv.conf`
— отдельные mount одного раздела ext4 `259:2`: монтировать можно не только
каталоги, но и файлы поверх файлов.

### Пересечение точки монтирования

Как path lookup узнаёт, что под каталогом `/proc` надо продолжать
не в корневой файловой системе, а в procfs? Через dentry. Когда на dentry
что-то монтируют, ему ставится флаг `DCACHE_MOUNTED`, и `step_into()`
(флаг входит в проверку `d_managed()`) уходит в медленный путь, где
`handle_mounts()` в режиме RCU вызывает:

```c
// linux: fs/namei.c
static bool __follow_mount_rcu(struct nameidata *nd, struct path *path)
{
	struct dentry *dentry = path->dentry;
	unsigned int flags = dentry->d_flags;

	if (unlikely(nd->flags & LOOKUP_NO_XDEV))
		return false;

	for (;;) {
		/*
		 * Don't forget we might have a non-mountpoint managed dentry
		 * that wants to block transit.
		 */
		if (unlikely(flags & DCACHE_MANAGE_TRANSIT)) {
			int res = dentry->d_op->d_manage(path, true);
			if (res)
				return res == -EISDIR;
			flags = dentry->d_flags;
		}

		if (flags & DCACHE_MOUNTED) {
			struct mount *mounted = __lookup_mnt(path->mnt, dentry);
			if (mounted) {
				path->mnt = &mounted->mnt;
				dentry = path->dentry = mounted->mnt.mnt_root;
				nd->state |= ND_JUMPED;
				nd->next_seq = read_seqcount_begin(&dentry->d_seq);
				flags = dentry->d_flags;
				// makes sure that non-RCU pathwalk could reach
				// this state.
				if (read_seqretry(&mount_lock, nd->m_seq))
					return false;
				continue;
			}
			if (read_seqretry(&mount_lock, nd->m_seq))
				return false;
		}
		return !(flags & DCACHE_NEED_AUTOMOUNT);
	}
}
```

`DCACHE_MOUNTED` означает «на этом dentry что-то смонтировано в каком-то
mount namespace», но не обязательно в нашем и не обязательно через
тот mount, по которому мы пришли. Поэтому `__lookup_mnt()` ищет mount
по паре (родительский mount, dentry):

```c
// linux: fs/namespace.c
static inline struct hlist_head *m_hash(struct vfsmount *mnt, struct dentry *dentry)
{
	unsigned long tmp = ((unsigned long)mnt / L1_CACHE_BYTES);
	tmp += ((unsigned long)dentry / L1_CACHE_BYTES);
	tmp = tmp + (tmp >> m_hash_shift);
	return &mount_hashtable[tmp & m_hash_mask];
}
/* ... */
struct mount *__lookup_mnt(struct vfsmount *mnt, struct dentry *dentry)
{
	struct hlist_head *head = m_hash(mnt, dentry);
	struct mount *p;

	hlist_for_each_entry_rcu(p, head, mnt_hash)
		if (&p->mnt_parent->mnt == mnt && p->mnt_mountpoint == dentry)
			return p;
	return NULL;
}
```

`mount_hashtable` — глобальная хеш-таблица всех mount, ключ — адреса
родительского mount и dentry точки монтирования. Найдя дочерний mount,
поиск переходит в его корень (`mnt_root`) и повторяет проверку в цикле:
на корень только что смонтированной файловой системы может быть
смонтировано что-то ещё (`mount` дважды на один каталог), и виден только
верхний слой. Каждое изменение дерева mount увеличивает seqcount
`mount_lock`, и поиск в режиме RCU проверяет его после перехода.

Пересечение в обратную сторону — по `..` из корня смонтированной
файловой системы — мы видели в `follow_dotdot()`: там используются поля
`mnt_parent` и `mnt_mountpoint`.

Из этой схемы следует знакомое поведение: если смонтировать что-то на
непустой каталог, его прежнее содержимое не исчезает, а становится
невидимым — поиск всегда «проваливается» в смонтированную файловую систему.
После размонтирования содержимое снова видно. А процесс, у которого
текущий каталог был внутри старого содержимого (его `pwd` — пара из
родительского mount и dentry ниже точки монтирования), продолжает
видеть старые файлы: его путь не проходит через точку монтирования.

### Как работает `mount(2)`

Классический системный вызов `mount(source, target, fstype, flags, data)`
— это много операций в одном вызове, и `path_mount()` первым делом
различает их по флагам:

```c
// linux: fs/namespace.c
	if ((flags & (MS_REMOUNT | MS_BIND)) == (MS_REMOUNT | MS_BIND))
		return do_reconfigure_mnt(path, mnt_flags);
	if (flags & MS_REMOUNT)
		return do_remount(path, sb_flags, mnt_flags, data_page);
	if (flags & MS_BIND)
		return do_loopback(path, dev_name, flags & MS_REC);
	if (flags & (MS_SHARED | MS_PRIVATE | MS_SLAVE | MS_UNBINDABLE))
		return do_change_type(path, flags);
	if (flags & MS_MOVE)
		return do_move_mount_old(path, dev_name);

	return do_new_mount(path, type_page, sb_flags, mnt_flags, dev_name,
			    data_page);
```

Перемонтирование только флагов mount (`MS_REMOUNT|MS_BIND`), перемонтирование
суперблока (`MS_REMOUNT`), bind mount (`MS_BIND`), смена типа propagation,
перенос (`MS_MOVE`) и, наконец, настоящее новое монтирование. Выше по
функции флаги `MS_*` разделены на флаги mount (`MNT_NOSUID`,
`MNT_READONLY`…) и флаги суперблока (`SB_RDONLY`, `SB_SYNCHRONOUS`…),
а `may_mount()` проверила `CAP_SYS_ADMIN` в user namespace, которому
принадлежит текущий mount namespace.

Новое монтирование:

```c
// linux: fs/namespace.c
static int do_new_mount(const struct path *path, const char *fstype,
			int sb_flags, int mnt_flags,
			const char *name, void *data)
{
	struct file_system_type *type;
	struct fs_context *fc;
	const char *subtype = NULL;
	int err = 0;

	if (!fstype)
		return -EINVAL;

	type = get_fs_type(fstype);
	if (!type)
		return -ENODEV;
	/* ... */
	fc = fs_context_for_mount(type, sb_flags);
	put_filesystem(type);
	if (IS_ERR(fc))
		return PTR_ERR(fc);

	/*
	 * Indicate to the filesystem that the mount request is coming
	 * from the legacy mount system call.
	 */
	fc->oldapi = true;

	if (subtype)
		err = vfs_parse_fs_string(fc, "subtype", subtype);
	if (!err && name)
		err = vfs_parse_fs_string(fc, "source", name);
	if (!err)
		err = parse_monolithic_mount_data(fc, data);
	if (!err && !mount_capable(fc))
		err = -EPERM;
	if (!err)
		err = do_new_mount_fc(fc, path, mnt_flags);

	put_fs_context(fc);
	return err;
}
```

1. `get_fs_type()` ищет тип по имени в списке `file_systems`. Если его
   нет, но он собран модулем, ядро пытается загрузить модуль
   `fs-<имя>` через `request_module()` и ищет снова.
2. `fs_context_for_mount()` создаёт `struct fs_context` и вызывает
   `init_fs_context` типа файловой системы.
3. Источник («`/dev/sda1`») и строка опций разбираются в параметры
   контекста: `parse_monolithic_mount_data()` режет строку `data`
   по запятым и передаёт каждую пару `ключ=значение` в `parse_param`
   файловой системы.
4. `do_new_mount_fc()` вызывает `fc_mount()`, который через `get_tree`
   файловой системы получает суперблок и корневой dentry (тот самый
   `get_tree_bdev()` или `get_tree_nodev()`, которые мы видели), создаёт
   новый `struct mount`. Затем `do_new_mount_fc()` блокирует точку
   монтирования (`LOCK_MOUNT`), и `do_add_mount()` подключает в неё
   новый mount: проверяет, что на том же месте не смонтировано то же
   самое, и вызывает
   `graft_tree()` → `attach_recursive_mnt()`, которая с учётом
   propagation создаёт копии для всех связанных mount и в конце для
   каждого вызывает `attach_mnt()`:

```c
// linux: fs/namespace.c
void mnt_set_mountpoint(struct mount *mnt,
			struct mountpoint *mp,
			struct mount *child_mnt)
{
	child_mnt->mnt_mountpoint = mp->m_dentry;
	child_mnt->mnt_parent = mnt;
	child_mnt->mnt_mp = mp;
	hlist_add_head(&child_mnt->mnt_mp_list, &mp->m_list);
}

static void make_visible(struct mount *mnt)
{
	struct mount *parent = mnt->mnt_parent;
	if (unlikely(mnt->mnt_mountpoint == parent->mnt.mnt_root))
		parent->overmount = mnt;
	hlist_add_head_rcu(&mnt->mnt_hash,
			   m_hash(&parent->mnt, mnt->mnt_mountpoint));
	list_add_tail(&mnt->mnt_child, &parent->mnt_mounts);
}
```

Подключение — это три связи: заполнить `mnt_mountpoint` и `mnt_parent`,
вставить mount в `mount_hashtable` (`hlist_add_head_rcu()` — с этого
момента его находит `__lookup_mnt()`, в том числе поиск без блокировок)
и добавить в список детей родителя. Всё это под `mount_lock`, так что
RCU-walk увидит изменение счётчика и перепроверит свой путь.

С точки зрения администратора всё выглядит так:

```text
# mkdir -p /mnt/t
# mount -t tmpfs -o size=16m,mode=0755 demo /mnt/t
# grep ' /mnt/t ' /proc/self/mountinfo
612 29 0:61 / /mnt/t rw,relatime shared:331 - tmpfs demo rw,size=16384k,mode=755,inode64
# umount /mnt/t
```

Строка `mountinfo` читается по полям: 612 — номер mount, 29 — номер
родителя (корень), `0:61` — анонимный номер нового суперблока tmpfs,
`/` — корень mount внутри файловой системы, `/mnt/t` — точка
монтирования, `rw,relatime` — флаги mount, `shared:331` — mount входит
в peer group 331 (об этом ниже), `-` — разделитель, дальше тип, источник
(`demo` — произвольная строка, у tmpfs устройства нет) и опции суперблока.
Опция `relatime` добавлена сама: `path_mount()` ставит `MNT_RELATIME` по
умолчанию, если не указано иное.

### Новый mount API

Один вызов `mount(2)` с флагами и строкой опций плохо подходит для
сложных случаев: ошибку в одной из десяти опций нельзя внятно сообщить
(только код ошибки и, может быть, строка в `dmesg`), нельзя создать
mount, не подключая его к дереву, нельзя атомарно настроить его, прежде
чем он станет виден. С ядра 5.2 есть набор вызовов, разбивающий
монтирование на шаги, и каждый шаг работает с descriptor:

1. `fsopen("tmpfs", flags)` создаёт `fs_context` и возвращает descriptor
   на него.
2. `fsconfig(fd, FSCONFIG_SET_STRING, "size", "16m", 0)` — по одному
   параметру за вызов. Сообщения об ошибках файловая система пишет
   в журнал контекста, и программа читает их обычным `read()` из того же
   descriptor.
3. `fsconfig(fd, FSCONFIG_CMD_CREATE, NULL, NULL, 0)` вызывает `get_tree`
   — создаётся или находится суперблок.
4. `fsmount(fd, flags, attrs)` создаёт `struct mount` и возвращает
   descriptor на его корень. Такой mount ещё не подключён ни к какому
   дереву: он «отсоединён» (detached), и с ним уже можно работать через
   `*at()`-вызовы.
5. `move_mount(mfd, "", AT_FDCWD, "/mnt/t", MOVE_MOUNT_F_EMPTY_PATH)`
   подключает его в точку монтирования.

К ним добавляются `open_tree()` (descriptor на существующий mount или его
копию — основа нового bind mount), `mount_setattr()` (изменить флаги
mount, в том числе рекурсивно для всего поддерева и с idmapping),
`fspick()` (открыть контекст существующего суперблока для
перенастройки), а с 6.8 — `statmount()` и `listmount()`, которыми
пользуется наша программа. Современный `mount` из util-linux использует
новый API, когда ядро его поддерживает:

```text
# strace -e trace=fsopen,fsconfig,fsmount,move_mount mount -t tmpfs -o size=16m demo /mnt/t
fsopen("tmpfs", FSOPEN_CLOEXEC)         = 3
fsconfig(3, FSCONFIG_SET_STRING, "source", "demo", 0) = 0
fsconfig(3, FSCONFIG_SET_STRING, "size", "16m", 0) = 0
fsconfig(3, FSCONFIG_CMD_CREATE, NULL, NULL, 0) = 0
fsmount(3, FSMOUNT_CLOEXEC, 0)          = 4
move_mount(4, "", AT_FDCWD, "/mnt/t", MOVE_MOUNT_F_EMPTY_PATH) = 0
+++ exited with 0 +++
```

Внутри ядра оба пути сходятся: старый `mount(2)` строит тот же
`fs_context` и вызывает те же `get_tree` и `do_add_mount()`.

### Bind mount

Bind mount (`mount --bind olddir newdir`) создаёт новый `struct mount`
для уже смонтированного суперблока, корнем которого становится не
`s_root`, а произвольный dentry — тот, на который указывает `olddir`.
Новый суперблок не создаётся, файловая система ничего не узнаёт:
`do_loopback()` находит путь-источник, копирует его mount функцией
`clone_mnt()` с другим корнем и подключает копию в точку назначения
тем же `graft_tree()`. Сердце копирования:

```c
// linux: fs/namespace.c
static void setup_mnt(struct mount *m, struct dentry *root)
{
	struct super_block *s = root->d_sb;

	atomic_inc(&s->s_active);
	m->mnt.mnt_sb = s;
	m->mnt.mnt_root = dget(root);
	m->mnt_mountpoint = m->mnt.mnt_root;
	m->mnt_parent = m;

	guard(mount_locked_reader)();
	mnt_add_instance(m, s);
}
```

Новый mount получает ссылку на суперблок (`s_active` — теперь
файловая система будет жить, пока жив и этот mount), корень — указанный
dentry, и пока не подключён — сам себе родитель. `mnt_add_instance()`
добавляет его в список `s_mounts` суперблока.

В контейнере, где мы работаем, bind mount используются для маскировки.
Четвёртое поле `mountinfo` — корень mount внутри его файловой системы:

```text
$ grep -E ' /proc/(sys|kcore) ' /proc/self/mountinfo
5822 5925 0:132 /sys /proc/sys ro,nosuid,nodev,noexec,relatime - proc proc rw
5827 5925 0:133 /null /proc/kcore rw,nosuid - tmpfs tmpfs rw,size=65536k,mode=755,inode64
$ stat -c '%n %t:%T %F' /proc/kcore
/proc/kcore 1:3 character special file
```

`/proc/sys` — bind mount каталога `/sys` того же суперблока procfs
(`0:132`) на самого себя, но с флагом mount `ro`: суперблок остаётся
`rw` (последнее поле), запись запрещена только через этот mount.
`/proc/kcore` (образ физической памяти) закрыт bind mount-ом файла
`/null` из tmpfs `/dev` (`0:133`): теперь по этому пути лежит устройство
`1:3`, то есть `/dev/null`, и чтение «памяти ядра» возвращает пустоту.
Обе маскировки работают на уровне дерева mount; procfs о них не знает.

### Propagation и mount namespace

Mount namespace — это отдельное дерево mount (`struct mnt_namespace` с
корнем `root` и rbtree всех своих mount). У каждой задачи он свой через
`current->nsproxy->mnt_ns`. Новый namespace создаётся
`clone(CLONE_NEWNS)` или `unshare(CLONE_NEWNS)` и сначала содержит
копию всего дерева родителя: каждый mount скопирован `clone_mnt()`.
После этого изменения в одном дереве по умолчанию не видны в другом —
на этом построены контейнеры (подробно — в главе 23).

Но полная изоляция не всегда нужна. Если администратор вставил флешку
и смонтировал её в `/media`, хочется, чтобы она появилась и в
namespace какого-нибудь сервиса. Для этого есть propagation —
распространение событий монтирования между mount. Каждый mount имеет
один из типов:

- **shared** — mount входит в peer group (группу «равных»,
  номер `mnt_group_id`, список `mnt_share`). Монтирование или
  размонтирование под любым членом группы повторяется под всеми
  остальными. В `mountinfo` — поле `shared:N`.
- **slave** — mount получает события от своего master (`mnt_master`,
  peer group, от которой он произошёл), но собственные события никуда
  не отправляет. Поле `master:N`.
- **private** — ни получает, ни отправляет. Полей нет. Так в нашем
  контейнере устроены все mount.
- **unbindable** — private, который к тому же нельзя использовать как
  источник bind mount.

Тип наследуется при копировании. Когда `clone_mnt()` копирует shared
mount, копия становится членом той же peer group (`list_add(&mnt->mnt_share,
&old->mnt_share)`), если не запрошена копия private или slave. Поэтому
при создании mount namespace копии shared mount оказываются связаны
с оригиналами, и монтирование в одном namespace появляется в другом.
systemd при загрузке делает весь корень shared (`mount --make-rshared /`),
а инструменты контейнеров сразу после `unshare()` делают своё дерево
slave или private, чтобы события хоста доходили до контейнера (или нет),
но не наоборот:

```text
# findmnt -o TARGET,PROPAGATION / /home
TARGET PROPAGATION
/      shared
/home  shared
# unshare --mount --propagation slave sh -c 'findmnt -o TARGET,PROPAGATION /'
TARGET PROPAGATION
/      private,slave
```

`unshare --mount` по умолчанию делает новое дерево полностью private:
иначе mount, сделанные внутри изолированного окружения, «утекали» бы
наружу через peer group. Сама логика распространения (`fs/pnode.c`,
функция `propagate_mnt()`) обходит дерево peer group и slave и для
каждого получателя создаёт копию нового mount через тот же `clone_mnt()`;
всё это делает `attach_recursive_mnt()` при каждом монтировании.

### Размонтирование

`umount(2)` (`umount2(target, flags)`) находит mount по пути и вызывает
`do_umount()`:

```c
// linux: fs/namespace.c
	event++;
	if (flags & MNT_DETACH) {
		umount_tree(mnt, UMOUNT_PROPAGATE);
		retval = 0;
	} else {
		smp_mb(); // paired with __legitimize_mnt()
		shrink_submounts(mnt);
		retval = -EBUSY;
		if (!propagate_mount_busy(mnt, 2)) {
			umount_tree(mnt, UMOUNT_PROPAGATE|UMOUNT_SYNC);
			retval = 0;
		}
	}
```

Обычное размонтирование проверяет, не занят ли mount: на каждый mount
держат ссылки открытые файлы (`f_path.mnt`), текущие и корневые каталоги
процессов, дочерние mount. `propagate_mount_busy(mnt, 2)` разрешает
ровно две ссылки — от родителя в дереве и от самого вызова `umount`, —
а при большем числе возвращается `EBUSY` («target is busy»). Найти
виновника помогают `fuser -m` и `lsof`, которые просматривают
`/proc/*/fd`, `/proc/*/cwd` и `/proc/*/maps`.

С `MNT_DETACH` (`umount -l`, lazy) проверки нет: `umount_tree()`
сразу убирает mount и всё поддерево из хеш-таблицы и из дерева
namespace, и новые поиски его больше не находят. Но процессы, которые
уже держат файлы или текущий каталог внутри, продолжают работать — их
`struct path` ссылается на mount напрямую, а не через дерево. Mount
освободится при отпускании последней ссылки, и только тогда, если
у суперблока не осталось других mount, `s_active` упадёт до нуля, и
`kill_sb` уничтожит экземпляр файловой системы.

### `mountinfo`, `statx()` и `statmount()`

Подведём итог тому, как дерево mount видно из user space.

`/proc/PID/mountinfo` — текстовое представление дерева mount того
namespace, в котором живёт процесс, с путями относительно его корня.
Поля, по порядку: номер mount, номер родителя, `st_dev` суперблока,
корень mount в файловой системе, точка монтирования, флаги mount,
необязательные поля propagation (`shared:N`, `master:N`,
`propagate_from:N`, `unbindable`), разделитель `-`, тип файловой
системы, источник и опции суперблока. Старый `/proc/mounts` (он же
`/proc/self/mounts`, на него ссылается `/etc/mtab`) показывает меньше:
источник, точку, тип и смесь опций mount и суперблока.

`statx()` с `STATX_MNT_ID` возвращает номер mount, через который найден
файл, а с `STATX_MNT_ID_UNIQUE` — 64-битный уникальный номер.
`fdinfo` открытого файла тоже содержит `mnt_id`, как мы видели. Этого
достаточно, чтобы надёжно ответить на вопрос «лежат ли два пути в одном
mount», который по `st_dev` не решается: у bind mount одного
суперблока `st_dev` одинаковый.

`listmount()` и `statmount()` дают то же, что `mountinfo`, но
структурированно и без разбора текста: список 64-битных идентификаторов
и для каждого — структуру `struct statmount` с нужными полями (маска
запроса выбирает, какие строки вычислять). Разбирать `mountinfo` в
системах с тысячами mount (хост с сотнями контейнеров) дорого, и
`systemd` и `libmount` переходят на эти вызовы. Наша программа
`mntinfo.c` строит таблицу именно так.

## Итоги

VFS — общий слой ядра между системными вызовами работы с файлами и
конкретными файловыми системами. Всё, что одинаково для всех файловых
систем, — разбор пути, проверка прав, кэширование имён и inode, таблицы
открытых файлов, подсчёт ссылок, дерево монтирования — VFS делает сама,
а файловой системе оставляет узкие операции через таблицы указателей на
функции. Объектная модель на C: структура с общими данными, указатель на
таблицу операций (`s_op`, `i_op`, `i_fop`, `d_op`, `f_op`) и частные
данные файловой системы — вложением (`ext4_inode_info` содержит
`struct inode`, `container_of()`) или указателем (`s_fs_info`,
`private_data`). Поэтому «всё есть файл»: pipe, сокет, устройство,
eventfd — это `struct file` со своей таблицей `file_operations`.

Тип файловой системы (`file_system_type`) регистрируется в списке
`file_systems` (`/proc/filesystems`); экземпляр — `struct super_block`
с номером устройства `s_dev` (он же `st_dev`), флагами `SB_*`, корнем
`s_root`, таблицей `super_operations` (выделение, запись и вытеснение
inode, `statfs`, `sync_fs`) и счётчиком активности `s_active`. Дисковые
файловые системы через `get_tree_bdev()` находят существующий суперблок
по номеру устройства, поэтому один раздел, смонтированный дважды, — это
один суперблок и два mount; файловые системы в памяти через
`get_tree_nodev()` создают новый экземпляр на каждое монтирование.

Inode — файл как объект: тип и права (`i_mode`), владелец, размер,
времена, `i_nlink` (число имён), `i_count` (ссылки в памяти),
`i_rwsem`, `i_mapping` с page cache, таблицы `i_op` и `i_fop`; имени
у inode нет. Inode cache — хеш-таблица по (суперблок, номер) с
`iget_locked()` и флагом `I_NEW`, гарантирующая один VFS-inode на файл.
Файлы устройств — inode с `i_rdev` и общими `def_chr_fops`/`def_blk_fops`,
драйвер подключается при открытии (`chrdev_open()` подменяет `f_op`).
Когда `i_count` падает до нуля, `iput_final()` оставляет inode в LRU,
если у него есть имена, или вызывает `evict()`, если `i_nlink` == 0;
поэтому удалённый открытый файл живёт до последнего `close()`, а
`linkat()` вернуть ему имя не может (кроме `O_TMPFILE` с `I_LINKABLE`).

Dentry — имя в каталоге: родитель `d_parent`, имя `d_name` (короткие
до 39 символов внутри структуры), `d_inode` или `NULL` для negative
dentry, `d_seq` для поиска без блокировок, `d_lockref` (spinlock и
счётчик в одном слове). Все dentry лежат в глобальной хеш-таблице
`dentry_hashtable` с ключом (родитель, имя), хеш учитывает адрес
родителя; `__d_lookup_rcu()` ищет без блокировок и записей в общую
память. Negative dentry запоминают отсутствие имён (их счётчики видны
в `/proc/sys/fs/dentry-state`); удаление неиспользуемого файла
превращает его dentry в negative, а используемого — убирает из хеша
(` (deleted)` в `/proc/PID/fd`). Неиспользуемые dentry и inode лежат
в LRU суперблока и сокращаются shrinker-ом `super_cache_scan()` со
вторым шансом по `DCACHE_REFERENCED`.

`struct file` — одно открытие: `f_mode` (вычисленные `FMODE_*`),
`f_flags`, `f_pos` с `f_pos_lock`, `f_path`, `f_op`, `f_cred`,
`private_data`, счётчик `f_ref`. Последний `fput()` откладывает
закрытие в task work (или в workqueue для потоков ядра), и `__fput()`
вызывает `f_op->release`, отпускает dentry и mount. Таблица descriptor
процесса — `files_struct` с `fdtable`: массив указателей, битовые карты
`open_fds`, `close_on_exec`, `full_fds_bits`; встроенная таблица на 64
номера, рост степенями двойки (`FDSize`), предел номера —
`RLIMIT_NOFILE` (`EMFILE`), системный предел числа файлов — `file-max`
(`ENFILE`). `alloc_fd()` выдаёт наименьший свободный номер, начиная
с `next_fd`; номер резервируется до открытия и заполняется
`fd_install()` после. Поиск файла по номеру идёт под RCU с защитой от
Spectre (`array_index_mask_nospec`) и перепроверкой после
`file_ref_get()`, а у однопоточного процесса — вовсе без атомарных
операций. `dup()` и `fork()` разделяют `struct file` (и позицию),
`O_CLOEXEC` — бит ячейки, а не файла.

`open()` → `do_sys_openat2()`: `build_open_flags()` раскладывает флаги на
`acc_mode`, `intent` и `lookup_flags`, `getname()` копирует путь,
`FD_ADD()` резервирует номер, `do_file_open()` выполняет `path_openat()`
в режиме RCU, при `ECHILD` — в REF-walk, при `ESTALE` — с
`LOOKUP_REVAL`. `path_init()` стартует с корня, текущего каталога
или `dfd`; `link_path_walk()` для каждого компонента проверяет право
`x`, хеширует имя по словам и вызывает `walk_component()`: `lookup_fast()`
(dcache, `d_revalidate`), при промахе `lookup_slow()` (`i_rwsem` на
чтение, `d_alloc_parallel()`, `i_op->lookup`), затем `step_into()`
с переходом через точки монтирования и символическими ссылками
(`MAXSYMLINKS` = 40 на весь поиск, `ELOOP`). `..` останавливается
в корне процесса и переходит через корни mount. RCU-walk не берёт
ссылок, полагаясь на RCU и счётчики `d_seq`, `mount_lock`, `rename_lock`,
и переходит в REF-walk через `try_to_unlazy()`; поиск стоит десятки
наносекунд на компонент. Последний компонент обрабатывает
`open_last_lookups()` (с `O_CREAT` — под `inode_lock` каталога), затем
`do_open()` проверяет права (`may_open()`), а `do_dentry_open()`
берёт ссылки, копирует `f_op` из `i_fop`, вызывает `f_op->open` и
вычисляет `FMODE_CAN_READ`/`CAN_WRITE`/`ATOMIC_POS`. `openat2()` с
`RESOLVE_*` ограничивает поиск: `BENEATH`, `IN_ROOT`, `NO_SYMLINKS`,
`NO_MAGICLINKS`, `NO_XDEV`, `CACHED`.

`read()`: `fdget_pos()` берёт `f_pos_lock`, только если файл разделён
и требует атомарной позиции; `vfs_read()` проверяет `FMODE_READ`
(`EBADF`), `FMODE_CAN_READ`, буфер и диапазон, ограничивает длину
`MAX_RW_COUNT`, вызывает `f_op->read` или `read_iter` через
`new_sync_read()` (`kiocb` + `iov_iter`), обновляет `rchar`/`syscr`.
Права проверяются только при открытии. Дальше работает файловая
система: ext4 выбирает DAX, `O_DIRECT` или `generic_file_read_iter()`
с page cache. Запись идёт под `i_rwsem`, и `O_APPEND` ставит позицию
на конец файла внутри блокировки — поэтому дописывание атомарно.

Mount (`struct mount` с `vfsmount`: `mnt_root`, `mnt_sb`, `mnt_flags`)
подключает поддерево суперблока в точку (`mnt_parent`,
`mnt_mountpoint`); место в дереве — `struct path` (mount, dentry).
Dentry точки монтирования помечен `DCACHE_MOUNTED`, и поиск
находит дочерний mount в `mount_hashtable` по (родительский mount,
dentry). `mount(2)` разбирает флаги в `path_mount()`, новое монтирование
идёт через `fs_context` и `get_tree`, подключение — `graft_tree()` и
`attach_mnt()`; новый API (`fsopen`, `fsconfig`, `fsmount`,
`move_mount`, `open_tree`, `mount_setattr`, `statmount`, `listmount`)
разбивает это на шаги с descriptor. Bind mount — новый mount того же
суперблока с другим корнем. Mount namespace — отдельное дерево;
propagation (shared, slave, private, unbindable, peer groups)
повторяет монтирования между связанными mount. `umount` отказывает
с `EBUSY`, если mount держат файлы или каталоги процессов, а
`MNT_DETACH` убирает его из дерева сразу, оставляя существующим
пользователям. Всё это видно в `/proc/PID/mountinfo`, `fdinfo`,
`statx()` (`STATX_MNT_ID_UNIQUE`) и `statmount()`.

## Вопросы для самопроверки

1. Почему в `struct inode` нет имени файла, а в `struct dentry` есть
   указатель на inode? Что было бы с жёсткими ссылками, будь наоборот?
2. Два процесса открыли один файл независимыми вызовами `open()`, ещё два
   получили один descriptor через `fork()`. Какие из них делят позицию
   чтения и почему? Где хранится позиция?
3. Почему `close(fd)` не обязательно вызывает `f_op->release` драйвера?
   Приведите два способа, которыми `struct file` может пережить
   `close()` своего descriptor.
4. Зачем `open()` резервирует номер descriptor до поиска пути, а
   записывает файл в таблицу только в конце? Что увидел бы другой поток
   при обратном порядке?
5. Процесс с `RLIMIT_NOFILE` = 1024 держит открытыми только descriptor
   0, 1, 2 и 1023. Сможет ли он открыть ещё один файл? А сделать
   `dup2(0, 1024)`? Сколько ячеек у его таблицы?
6. Почему однопоточный процесс получает `struct file` по номеру без
   атомарных операций, а многопоточный — нет? Что могло бы пойти не так?
7. Что такое negative dentry, когда он создаётся и почему его наличие
   ускоряет запуск программ? Как его существование можно доказать без
   прав root?
8. Объясните, зачем RCU-walk нужны счётчики `d_seq`, `mount_lock` и
   `rename_lock`. Что произойдёт, если во время поиска пути другой
   процесс переименует один из каталогов этого пути?
9. Почему путь `/proc/..` ведёт в `/`, хотя у корневого dentry procfs
   `d_parent` указывает на него самого?
10. Чем `RESOLVE_BENEATH` отличается от `RESOLVE_IN_ROOT`? Для какой
    задачи подходит каждый?
11. Почему `read()` по descriptor, открытому только на запись, возвращает
    `EBADF`, а не `EACCES`? Что произойдёт с уже открытым descriptor, если
    у файла отобрать права командой `chmod 000`?
12. Два процесса пишут в один лог-файл, каждый открыл его сам. В каком
    случае их записи могут затереть друг друга и как `O_APPEND` этого
    избегает? На каком уровне ядра это гарантируется?
13. Один раздел ext4 смонтирован в `/a` и `/b`. Сколько суперблоков и
    сколько mount в ядре? Можно ли сделать `/a` только для чтения, а `/b`
    — нет? А наоборот, сделать суперблок только для чтения через один
    из mount?
14. Как path lookup узнаёт, что под каталогом `/proc` нужно продолжать
    в другой файловой системе? Почему для этого недостаточно знать
    только dentry каталога?
15. Почему файлы каталога, на который смонтировали другую файловую
    систему, остаются доступны процессу, чей текущий каталог находился
    внутри него до монтирования?
16. `umount /mnt` возвращает «target is busy». Какие ссылки на mount
    могут этому мешать и чем `umount -l` отличается по семантике?
17. Зачем существует новый mount API (`fsopen`, `fsmount`, `move_mount`),
    если старый `mount(2)` умеет всё то же самое?

## Лабораторные работы

Все программы лабораторных лежат в `examples/14-vfs` и собираются
командой `make` в этом каталоге (вместе с модулем ядра `hellofs.ko`);
`make test` проверяет, что программы ведут себя так, как описано в главе.
Команды ниже выполняются из этого каталога.

### Лабораторная работа 1. Таблица file descriptor изнутри

**Цель.** Увидеть разделение «номер → ячейка таблицы → `struct file`»
на живом процессе: что хранится в ячейке, что в открытом файле, что
делят `dup()` и `fork()`, как таблица растёт и чем ограничена.

**Шаги.**

1. Соберите программы и запустите `fdtable`:

   ```text
   $ make
   $ build/fdtable
   ```

2. Повторите то же самое средствами shell. Перенаправления bash — это
   `open()` и `dup2()`, а `/proc/$$/fdinfo` показывает таблицу самой
   оболочки:

   ```text
   $ bash -c 'exec 3</etc/passwd 4>>build/log 5<&3; read -n 10 x <&3
   >   ls -l /proc/$$/fd/3 /proc/$$/fd/4 /proc/$$/fd/5 | awk "{print \$9, \$10, \$11}"
   >   grep -H . /proc/$$/fdinfo/[345] | grep -v ino'
   ```

3. Посмотрите, как растёт таблица и как действует `RLIMIT_NOFILE`:

   ```text
   $ build/fdsize
   ```

4. Сравните пределы — процесса, системы и потолок для лимита:

   ```text
   $ ulimit -Sn; ulimit -Hn
   $ cat /proc/sys/fs/nr_open /proc/sys/fs/file-nr
   ```

**Ожидаемый результат.** Вывод `fdtable` совпадает с разобранным в
разделе «`dup()`, `fork()` и close-on-exec»: номера выдаются по
наименьшему свободному, позиция общая у `dup()` и после `fork()`,
`O_CLOEXEC` есть только у исходной ячейки. Эксперимент с shell
показывает то же на настоящей оболочке:

```text
/proc/170058/fd/3 -> /etc/passwd
/proc/170058/fd/4 -> /home/claudeuser/workspace/examples/14-vfs/build/log
/proc/170058/fd/5 -> /etc/passwd
/proc/170058/fdinfo/3:pos:	10
/proc/170058/fdinfo/3:flags:	0100000
/proc/170058/fdinfo/3:mnt_id:	5923
/proc/170058/fdinfo/4:pos:	0
/proc/170058/fdinfo/4:flags:	0102001
/proc/170058/fdinfo/4:mnt_id:	5935
/proc/170058/fdinfo/5:pos:	10
/proc/170058/fdinfo/5:flags:	0100000
/proc/170058/fdinfo/5:mnt_id:	5923
```

`5<&3` — это `dup2(3, 5)`, и чтение 10 байтов через descriptor 3 сдвинуло
позицию и у 5: один `struct file`. У `4>>build/log` в флагах `02001` —
`O_APPEND|O_WRONLY`. `mnt_id` у `/etc/passwd` — номер mount корня
(5923), у лога — номер mount рабочего каталога (5935): файлы лежат
в разных mount, и `fdinfo` это показывает. `fdsize` даёт рост таблицы
64 → 128 → 256 → 512 и скачок до 8192 после `dup2(0, 5000)`; лимит
действует на величину номера, а не на количество открытых файлов.

**Задания со звёздочкой.**

1. Напишите программу, которая создаёт два потока, и в одном потоке
   читает из файла по одному байту, а в другом делает `lseek()` в начало.
   Сравните с вариантом, где у каждого потока свой `open()`. Найдите
   в `fs/file.c` условие, при котором `fdget_pos()` берёт `f_pos_lock`,
   и объясните результат.
2. `dup2(0, 1000000)` при `ulimit -n 1048576`: сколько памяти займёт
   таблица? Проверьте по `FDSize` и по `VmRSS`/`Slab` в `/proc/self/status`
   и `/proc/meminfo`. Почему у `fork()` такого процесса растёт стоимость?
3. Передайте descriptor другому процессу через `pidfd_getfd()` (нужен
   `pidfd_open()` и право ptrace над целью). Будет ли у полученного
   descriptor общая позиция с исходным? Проверьте через `fdinfo`.
4. Bash выдаёт номер для `exec {fd}</etc/passwd` начиная с 10. Найдите
   в `strace` bash, каким вызовом он это делает (`fcntl(F_DUPFD, 10)`),
   и объясните, какой аргумент `alloc_fd()` при этом меняется.

### Лабораторная работа 2. Inode, имена и удалённые файлы

**Цель.** Разобраться в различии между файлом (inode) и его именами
(dentry), в двух счётчиках `i_nlink` и `i_count` и в том, когда файл
действительно исчезает.

**Шаги.**

1. Прочитайте и запустите `names.c` (листинг приведён в разделе
   «Счётчики `i_count` и `i_nlink`»):

   ```text
   $ build/names
   ```

2. Создайте большой файл, держите его открытым в shell, удалите имя
   и посмотрите, что видно через `/proc`:

   ```text
   $ cd build
   $ bash -c 'dd if=/dev/zero of=big bs=1M count=50 status=none; exec 7<big; rm big
   >   ls -l /proc/$$/fd/7 | awk "{print \$9, \$10, \$11, \$12}"
   >   stat -L -c "size=%s links=%h ino=%i" /proc/$$/fd/7
   >   cp /proc/$$/fd/7 rescued; ls -l rescued | awk "{print \$5, \$9}"
   >   find /proc/$$/fd -lname "*(deleted)" -printf "%p -> %l\n"'
   $ rm rescued; cd ..
   ```

3. Сравните `st_dev`/`st_ino` двух жёстких ссылок и файла, скопированного
   командой `cp`:

   ```text
   $ echo x > build/a; ln build/a build/b; cp build/a build/c
   $ stat -c '%n dev=%d ino=%i links=%h' build/a build/b build/c
   ```

**Ожидаемый результат.** `names` показывает четыре эффекта: два имени
одного inode (`nlink=2`), чтение удалённого открытого файла (`nlink=0`,
` (deleted)` в `/proc/self/fd`), отказ `linkat()` вернуть имя такому файлу
и успешный `linkat()` для `O_TMPFILE`, после которого открытый файл
по-прежнему ссылается на свой безымянный dentry `#<inode>`. Эксперимент
с shell даёт:

```text
/proc/170071/fd/7 -> /home/claudeuser/workspace/examples/14-vfs/build/big (deleted)
size=52428800 links=0 ino=7210870
52428800 rescued
/proc/170071/fd/7 -> /home/claudeuser/workspace/examples/14-vfs/build/big (deleted)
```

У файла нет ни одного имени, но 50 МиБ данных на диске и inode живут:
их держит `struct file` shell через dentry. `stat -L` и `cp` открывают
магическую ссылку `/proc/$$/fd/7`, и `nd_jump_link()` подставляет в поиск
`f_path` открытого файла — поэтому удалённый файл можно скопировать,
хотя по имени его не найти. `find -lname '*(deleted)'` — стандартный
способ найти процессы, удерживающие удалённые файлы. После выхода
из `bash -c` последняя ссылка отпускается, `iput_final()` видит
`i_nlink` == 0, и ext4 освобождает блоки. В шаге 3 у `a` и `b` один номер
inode и `links=2`, у `c` — свой inode и `links=1`.

**Задания со звёздочкой.**

1. Удалите исполняемый файл работающей программы (`cp /bin/sleep build/s;
   build/s 100 & rm build/s`). Что покажет `ls -l /proc/<pid>/exe`?
   Попробуйте открыть исполняемый файл работающей программы на запись
   до удаления: какую ошибку вы получите и какое поле inode за неё
   отвечает?
2. Создайте файл через `O_TMPFILE`, запишите в него данные и дайте ему имя
   через `linkat(fd, "", AT_FDCWD, "name", AT_EMPTY_PATH)`. Почему этот
   вариант работает без прав root, хотя в документации `AT_EMPTY_PATH`
   для `linkat()` упоминается `CAP_DAC_READ_SEARCH`? Найдите проверку
   `LOOKUP_LINKAT_EMPTY` в `path_init()`.
3. Переименуйте каталог, в котором находится текущий каталог shell
   (`mkdir -p x/y; cd x/y; mv ../../x ../../z; pwd; /bin/pwd`). Почему
   встроенный `pwd` и `/bin/pwd` отвечают по-разному? Что хранит
   `fs_struct->pwd` и как `getcwd()` строит путь?

### Лабораторная работа 3. Path lookup и dcache

**Цель.** Измерить стоимость path lookup, увидеть negative dentry,
предел символических ссылок и режим `LOOKUP_CACHED` на практике.

**Шаги.**

1. Измерьте стоимость поиска в зависимости от глубины пути:

   ```text
   $ build/walkcost
   ```

2. Посмотрите, как неудачные поиски наполняют dcache negative dentry:

   ```text
   $ cat /proc/sys/fs/dentry-state
   $ build/negdent 20000
   ```

3. Посчитайте, сколько обращений к файловой системе делает запуск
   интерпретатора Python и сколько из них ищут несуществующие файлы:

   ```text
   $ strace -e trace=%file -o /tmp/trace.txt python3 -c pass
   $ wc -l < /tmp/trace.txt; grep -c ENOENT /tmp/trace.txt
   $ grep ENOENT /tmp/trace.txt | head -3 | cut -c1-100
   ```

4. Проверьте предел символических ссылок и флаги `openat2()`:

   ```text
   $ build/symloop
   $ build/resolve
   ```

**Ожидаемый результат.** `walkcost` показывает постоянную часть
(около 300 нс) и добавку порядка 30 нс на каждый компонент; поиск от descriptor каталога стоит столько же, сколько
поиск одного компонента:

```text
64       2226
faccessat(fd of depth 63, "d"): 313
"d/./d/../d/./d/../d": 540
```

Абсолютные числа зависят от нагрузки на машину; важна форма
зависимости. `negdent` добавляет ровно по одному dentry на каждое
отсутствующее имя, и все они negative и неиспользуемые:

```text
lookups of missing names: 20000
nr_dentry     918057 ->   938057  (+20000)
nr_unused     788730 ->   808730  (+20000)
nr_negative   568943 ->   588943  (+20000)
first pass  1750 ns per stat()
second pass 642 ns per stat()
```

В файле 94 строки: 93 файловых системных вызова и последняя строка
`+++ exited with 0 +++`. Из этих вызовов 26 заканчиваются `ENOENT`:

```text
94
26
access("/etc/ld.so.preload", R_OK)      = -1 ENOENT (No such file or directory)
openat(AT_FDCWD, "/usr/lib/locale/locale-archive", O_RDONLY|O_CLOEXEC) = -1 ENOENT (No such file or 
openat(AT_FDCWD, "/usr/share/locale/locale.alias", O_RDONLY|O_CLOEXEC) = -1 ENOENT (No such file or 
```

При втором и последующих запусках все эти ответы даёт dcache.
`symloop` проходит 40 ссылок и отказывает на 41-й, `resolve` даёт
таблицу, разобранную в разделе об `openat2()`; первая её строка
(`EAGAIN`) и вторая (`ENOENT`) — прямое наблюдение negative dentry.

**Задания со звёздочкой.**

1. Измените `walkcost.c` так, чтобы последний компонент был символической
   ссылкой на каталог той же глубины. Как изменилось время и почему?
   Сделайте ссылку длиной больше 60 символов (ext4 перестанет хранить её
   в inode) и сравните.
2. Перепишите `negdent.c` на `openat2()` с `RESOLVE_CACHED` вместо
   `stat()` во втором проходе. Все ли вызовы вернут `ENOENT`? Что будет,
   если между проходами выполнить `sync; echo 2 > /proc/sys/vm/drop_caches`
   (под root)?
3. Сравните стоимость `stat()` и `access()` из `walkcost` на хосте без
   AppArmor (или под профилем `unconfined`) и в контейнере. Объясните
   разницу, найдя в `security/apparmor/lsm.c` функцию
   `apparmor_inode_getattr()` и то, что она вызывает.
4. Найдите в `fs/namei.c`, где обрабатывается `LOOKUP_DIRECTORY` и почему
   путь с завершающим `/` (`open("file/", ...)`) даёт `ENOTDIR` для
   обычного файла.

### Лабораторная работа 4. Дерево монтирования

**Цель.** Научиться читать дерево mount через `mountinfo`, `statmount()`
и `statx()`, отличать суперблок от mount и увидеть bind mount,
наложение монтирований и propagation в действии.

**Шаги.**

1. Перечислите mount своего namespace и определите mount для нескольких
   путей:

   ```text
   $ build/mntinfo
   $ build/mntinfo /proc/self/status /etc/hosts /dev/shm/ /
   ```

2. Найдите в `mountinfo` mount с одинаковым третьим полем (один
   суперблок) и mount, у которых корень (четвёртое поле) не `/`:

   ```text
   $ awk '{print $3}' /proc/self/mountinfo | sort | uniq -c | sort -rn | head -3
   $ awk '$4 != "/" {print $1, $3, $4, $5}' /proc/self/mountinfo | head -5
   ```

3. Под root проделайте bind mount, наложение монтирований и lazy
   umount:

   ```text
   # mkdir -p /mnt/a /mnt/b
   # mount -t tmpfs demo /mnt/a
   # echo first > /mnt/a/file
   # mount --bind /mnt/a /mnt/b
   # cat /mnt/b/file
   first
   # grep -E ' /mnt/(a|b) ' /proc/self/mountinfo
   612 29 0:61 / /mnt/a rw,relatime shared:331 - tmpfs demo rw,inode64
   613 29 0:61 / /mnt/b rw,relatime shared:331 - tmpfs demo rw,inode64
   # mount -o remount,bind,ro /mnt/b
   # echo second > /mnt/b/file
   bash: /mnt/b/file: Read-only file system
   # echo second > /mnt/a/file
   # mount -t tmpfs other /mnt/a
   # ls /mnt/a
   # umount /mnt/a; cat /mnt/a/file
   second
   # cd /mnt/b; umount /mnt/b
   umount: /mnt/b: target is busy.
   # umount -l /mnt/b; ls; cd /
   file
   # umount /mnt/a
   ```

4. Под root проверьте propagation между mount namespace. На хосте
   с systemd корень уже shared (`findmnt -o PROPAGATION /`), поэтому
   события монтирования под `/mnt` распространяются:

   ```text
   # unshare --mount --propagation slave sleep 30 &
   # sleep 1; mount -t tmpfs late /mnt/a
   # nsenter --target $! --mount findmnt -o TARGET,PROPAGATION /mnt/a
   TARGET PROPAGATION
   /mnt/a private,slave
   # umount /mnt/a
   ```

**Ожидаемый результат.** Таблица `mntinfo` и строки `mountinfo`
совпадают по номерам mount и номерам устройств; несколько mount с одним
`major:minor` — это один суперблок (в контейнере — `0:132` procfs,
`0:133` tmpfs `/dev`, `0:148` маскирующий tmpfs, `259:2` раздел ext4).
Mount с корнем не `/` — bind mount части файловой системы: `/bus`,
`/sys` procfs, `/null` tmpfs.

В шаге 3 `/mnt/a` и `/mnt/b` — два mount одного суперблока `0:61`, поэтому
файл виден в обоих. Bind mount унаследовал peer group (`shared:331`):
`/mnt` на хосте shared, и копия попала в ту же группу. `remount,bind,ro`
меняет флаги только mount `/mnt/b` (`MNT_READONLY`, путь
`do_reconfigure_mnt()`); запись через `/mnt/a` проходит, потому что
суперблок остался `rw`. Второй tmpfs на `/mnt/a` закрывает первый
(`ls` пуст), после его размонтирования файл снова виден. `umount /mnt/b`,
пока shell стоит внутри, даёт `EBUSY` — `pwd` держит ссылку на mount;
`umount -l` убирает mount из дерева, но текущий каталог shell продолжает
работать и показывает `file`.

В шаге 4 namespace, созданный с `--propagation slave`, получает событие
монтирования из основного namespace: tmpfs `late` появляется и там.
Обратное не работает: mount внутри slave-namespace наружу не попадёт.

**Задания со звёздочкой.**

1. Повторите шаг 4 с `--propagation private`. Затем сделайте внутри
   namespace монтирование и проверьте, видно ли оно снаружи, для типов
   `shared` и `slave`. Сопоставьте результат с полями `mnt_share`,
   `mnt_master`, `mnt_slave_list` в `struct mount`.
2. Напишите программу, которая монтирует tmpfs новым API: `fsopen()`,
   два `fsconfig()`, `fsmount()` и `move_mount()`. Прочитайте из
   descriptor `fsopen()` сообщение об ошибке, передав неверную опцию
   (`fsconfig(fd, FSCONFIG_SET_STRING, "nosuchopt", "1", 0)`).
3. Сделайте `mount --rbind / /mnt/root` и посмотрите, сколько mount
   появилось. Почему `--rbind` на корне без `--make-rslave` опасен на
   хосте с systemd, где `/` shared?
4. Через `statx()` получите `stx_mnt_id` для `/etc/hosts` и для `/etc`
   в контейнере. Почему `st_dev` у них может совпадать или не совпадать,
   а `mnt_id` различается?

### Лабораторная работа 5. Своя файловая система

**Цель.** Посмотреть на VFS со стороны файловой системы: зарегистрировать
тип, создать суперблок, inode и dentry, реализовать `file_operations`
и проследить, как системные вызовы доходят до них.

**Шаги.**

1. Изучите модуль `hellofs.c`. Он строит файловую систему из трёх
   файлов с помощью библиотеки `fs/libfs.c`: `simple_fill_super()`
   создаёт корневой каталог и по одному inode и dentry на каждый элемент
   таблицы `tree_descr`, назначая inode заданные `file_operations`.
   Регистрация и суперблок:

```c
{{#include ../../examples/14-vfs/hellofs.c:super}}
```

2. Операции файлов. `hellofs_open()` вызывается из `do_dentry_open()`
   при каждом открытии, функции чтения используют
   `simple_read_from_buffer()`, которая копирует часть буфера с позиции
   `*ppos` и сдвигает позицию:

```c
{{#include ../../examples/14-vfs/hellofs.c:fops}}
```

3. Соберите модуль (он собирается вместе с примерами), загрузите его,
   смонтируйте и поработайте с файлами:

   ```text
   $ make
   # insmod hellofs.ko
   # grep hellofs /proc/filesystems
   nodev	hellofs
   # mkdir -p /mnt/h
   # mount -t hellofs none /mnt/h
   # ls -li /mnt/h
   total 0
   2 -r--r--r-- 1 root root 0 Dec 25 21:10 hello
   4 -rw-r--r-- 1 root root 0 Dec 25 21:10 note
   3 -r--r--r-- 1 root root 0 Dec 25 21:10 opens
   # cat /mnt/h/hello
   hello from hellofs
   # echo "first note" > /mnt/h/note
   # cat /mnt/h/note
   first note
   # cat /mnt/h/opens
   4
   # stat -f -c '%T magic=0x%t' /mnt/h
   UNKNOWN (0x48454c4f) magic=0x48454c4f
   # dmesg | tail -4
   [ 5012.331875] hellofs: open ino=2 by pid 4127
   [ 5019.204113] hellofs: open ino=4 by pid 4096
   [ 5023.718540] hellofs: open ino=4 by pid 4131
   [ 5027.902366] hellofs: open ino=3 by pid 4133
   ```

4. Проследите путь вызовов через `strace` и попробуйте выгрузить
   модуль, пока файловая система смонтирована:

   ```text
   # strace -e trace=openat,read cat /mnt/h/hello 2>&1 | tail -4
   openat(AT_FDCWD, "/mnt/h/hello", O_RDONLY) = 3
   read(3, "hello from hellofs\n", 131072) = 19
   read(3, "", 131072)                     = 0
   +++ exited with 0 +++
   # rmmod hellofs
   rmmod: ERROR: Module hellofs is in use
   # umount /mnt/h
   # rmmod hellofs
   ```

**Ожидаемый результат.** После `insmod` тип появляется в
`/proc/filesystems` с пометкой `nodev` (флага `FS_REQUIRES_DEV` нет).
`mount` вызывает `hellofs_init_fs_context()`, затем `get_tree_nodev()`
создаёт суперблок с анонимным номером и вызывает `hellofs_fill_super()`.
Номера inode — индексы в таблице `tree_descr` (2, 3, 4; номер 1 занят
корнем). Размер файлов 0: `simple_fill_super()` его не задаёт, и
`ls` не знает, сколько байтов вернёт `read()` — так же устроены файлы
`/proc` и `/sys`. `ls` не открывает файлы, а только читает каталог
и делает `statx()`, поэтому счётчик открытий не растёт. Четыре открытия
— `cat hello`, перенаправление `>` в `note` (bash открывает с
`O_WRONLY|O_CREAT|O_TRUNC`; файл уже есть, поэтому создавать ничего не
надо), `cat note` и сам `cat opens`: его `open()` случился раньше
`read()`, и он видит себя. `stat -f` показывает нашу магическую константу
`s_magic`, которую `stat` не знает.

`strace` показывает, что `cat` читает блоками по 128 КиБ, а второе
чтение возвращает 0: `simple_read_from_buffer()` при `*ppos`, равном
длине текста, отдаёт ноль байтов — конец файла. Модуль нельзя выгрузить,
пока есть суперблок: `fs_context` и суперблок держат ссылку на модуль
через поле `owner` в `file_system_type`, а открытые файлы — через
`owner` в `file_operations` (`fops_get()` в `do_dentry_open()`).

**Задания со звёздочкой.**

1. Добавьте файл `whoami`, который при чтении возвращает PID и имя
   процесса (`current->comm`), читающего его. Почему `cat whoami` и
   `head -c 100 whoami` показывают разные имена?
2. Сейчас каждый `mount -t hellofs` создаёт новый экземпляр со своим
   счётчиком. Замените `get_tree_nodev()` на `get_tree_single()` и
   проверьте, что два монтирования показывают общий счётчик. Посмотрите
   на третье поле их строк в `mountinfo`.
3. Реализуйте `.write_iter` и `.read_iter` вместо `.write` и `.read`
   (используйте `copy_to_iter()`/`copy_from_iter()`) и проверьте, что
   `readv()` и `cat` работают одинаково. Какая функция VFS вызывалась
   раньше и какая теперь?
4. Сделайте `note` доступной через `mmap()`. Почему простого `.mmap`
   недостаточно и что потребуется от `address_space` inode?
