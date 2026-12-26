# Сетевой стек

## Общая картина

Программа вызывает `send()` на сокете, и через несколько микросекунд на
другой машине — или на этой же, через интерфейс loopback, — другая
программа получает эти байты из `recv()`. Между двумя вызовами работает
самая большая подсистема ядра (kernel): сетевой стек. Он делает три вещи,
которых не умеет ни одно устройство (device) само по себе. Во-первых,
мультиплексирует: на машине тысячи соединений, а сетевая карта одна, и
каждый пришедший пакет нужно отдать именно тому сокету, которому он
адресован. Во-вторых, обеспечивает надёжность: сеть теряет, переставляет
и дублирует пакеты, а TCP поверх неё даёт программе упорядоченный поток
байтов без потерь. В-третьих, распределяет ресурсы: не даёт одному
отправителю переполнить получателя или сеть между ними. В этой главе мы
проследим путь данных через все слои стека, от системного вызова (system
call) до регистров сетевой карты и обратно.

Глава строится вокруг нескольких объектов ядра, и стоит сразу назвать их.

1. **Сокет** — то, что видит программа. В user space это file
   descriptor; в ядре за ним стоят два объекта. `struct socket` — верхний,
   «BSD-уровень», связанный с файлом (file) и таблицей операций
   `proto_ops` (`bind`, `connect`, `sendmsg`...). `struct sock` — нижний,
   «сетевой» уровень: очереди пакетов, буферы, состояние протокола. Для
   TCP `struct sock` — это начало гораздо большей структуры `tcp_sock`, в
   которой живут номера последовательности, окна и таймеры.
2. **`sk_buff`** (skb) — пакет внутри ядра. Это описатель: указатели на
   буфер с данными и заголовками, длины, ссылка на устройство и на сокет.
   Пакет проходит весь стек, не копируясь: каждый уровень лишь сдвигает
   указатель `data`, добавляя или снимая свой заголовок.
3. **`net_device`** — сетевой интерфейс: loopback, Ethernet-карта,
   виртуальное устройство. Драйвер (driver) реализует для него таблицу
   `net_device_ops`, главная функция в которой — `ndo_start_xmit()`,
   «отправь этот skb».
4. **Обработчики протоколов** — IP, TCP, UDP. Они зарегистрированы в
   таблицах по номерам: пакет с EtherType `0x0800` попадает в `ip_rcv()`,
   IP-пакет с полем протокола 6 — в `tcp_v4_rcv()`.
5. **Netfilter** — пять точек в пути пакета через IP (hooks), куда
   другие подсистемы вешают свои функции: межсетевой экран nftables,
   отслеживание соединений conntrack, NAT.

Путь пакета на приём выглядит так. Сетевая карта записывает пришедший
кадр в память по DMA, в буфер, который драйвер заранее положил в кольцо
дескрипторов, и поднимает прерывание (interrupt). Обработчик прерывания
почти ничего не делает: запрещает дальнейшие прерывания от этой очереди
карты и ставит в очередь на опрос её NAPI-контекст. NAPI (New API) — это
механизм, который переключает приём с прерываний на опрос, когда пакеты
идут потоком. Опрос выполняется в softirq `NET_RX` (см. главу 18): функция
`net_rx_action()` вызывает метод `poll` драйвера, тот забирает из кольца
обычно до 64 пакетов, заворачивает каждый в `sk_buff` и отдаёт стеку. Дальше
пакет поднимается по уровням: `__netif_receive_skb_core()` раздаёт копии
снифферам вроде `tcpdump` и вызывает обработчик протокола; `ip_rcv()`
проверяет заголовок, проводит пакет через netfilter, ищет маршрут и,
если пакет адресован этой машине, отдаёт его `tcp_v4_rcv()`; TCP находит
сокет по четвёрке адресов и портов в хеш-таблице, обрабатывает сегмент,
кладёт данные в очередь приёма сокета и будит процесс (process), спящий
в `recv()`. Всё это, от `poll` драйвера до постановки в очередь сокета,
происходит в одном softirq, без переключения на другую задачу (task).

Путь на передачу идёт обратно. `send()` копирует данные из user space в
skb и ставит их в очередь отправки сокета. TCP решает, сколько можно
отправить прямо сейчас: это минимум из окна получателя и окна перегрузки
(congestion window). Каждому сегменту TCP строит заголовок, IP добавляет
свой, находит маршрут и следующий узел, подсистема соседей (neighbour)
дописывает заголовок канального уровня с MAC-адресом. Готовый кадр
попадает в `dev_queue_xmit()` и оттуда — в qdisc (queueing discipline),
очередь с дисциплиной обслуживания, которая решает, в каком порядке и с
какой скоростью кадры уходят в устройство. Из qdisc кадр забирает драйвер
через `ndo_start_xmit()`: кладёт дескриптор в кольцо передачи и сообщает
карте. Когда карта отправит кадр, она поднимет прерывание, и драйвер
освободит skb.

```text
        user space:   send()                                 recv()
  ─────────────────────│──────────────────────────────────────↑────────────
        сокет          │ tcp_sendmsg()           sk_receive_queue → wake up
                       ↓                                      │
        TCP       tcp_write_xmit()  окна: rwnd, cwnd     tcp_v4_rcv()
                       ↓                                      ↑ поиск сокета
        IP        ip_queue_xmit()                         ip_local_deliver()
                       ↓  netfilter: OUTPUT, POSTROUTING      ↑ netfilter: INPUT
                  ip_finish_output2() → neighbour         ip_rcv()
                       ↓                                      ↑ netfilter: PREROUTING
        устройство dev_queue_xmit() → qdisc           __netif_receive_skb_core()
                       ↓                                      ↑ GRO
        драйвер   ndo_start_xmit()                    NAPI poll  (softirq NET_RX)
                       ↓ кольцо TX, DMA                       ↑ кольцо RX, DMA
  ─────────────────────│──────────────────────────────────────│────────────
        сетевая карта  ↓ кадр в сеть              кадр из сети ↑ IRQ → napi_schedule()
```

Внутри этой картины есть два механизма управления скоростью, и их
важно различать с самого начала. Flow control (управление потоком)
защищает получателя: получатель объявляет в каждом сегменте окно — сколько
байтов он готов принять, — и отправитель не может выйти за его край. Если
программа-получатель не читает, окно сжимается до нуля, и отправитель
останавливается. Congestion control (управление перегрузкой) защищает
сеть между ними: отправитель сам оценивает, сколько данных можно держать
«в полёте», не вызывая потерь в маршрутизаторах, и хранит эту оценку в
переменной cwnd. Алгоритм, который двигает cwnd, в Linux сменный: CUBIC по
умолчанию, Reno, BBR и другие оформлены как модули (module).

Netfilter стоит особняком: это не уровень стека, а набор точек
расширения в нём. В пути IP есть пять hooks — `PRE_ROUTING` сразу после
приёма, `LOCAL_IN` перед доставкой в локальный сокет, `FORWARD` для
транзитных пакетов, `LOCAL_OUT` для пакетов, созданных на этой машине, и
`POST_ROUTING` перед отправкой в устройство. В каждой точке ядро вызывает
по порядку приоритетов зарегистрированные функции, и каждая выносит
вердикт: пропустить, отбросить, поставить в очередь user space. nftables —
современный межсетевой экран Linux — регистрирует в этих точках свои
цепочки и выполняет правила на маленькой виртуальной машине внутри ядра;
conntrack запоминает соединения, чтобы правила могли говорить «пакеты уже
установленных соединений»; NAT переписывает адреса.

Глава идёт в таком порядке. Сначала — зачем сетевой стек нужен и почему
он в ядре. Затем объекты: сокет от `socket(2)` до `struct sock`, пакет
`sk_buff` и устройство `net_device`. Потом два пути пакета — приём (NAPI,
softirq, page_pool и XDP, GRO, IP, поиск сокета) и передача (TCP, IP, соседи, qdisc,
драйвер). Дальше — TCP изнутри: состояния, установление соединения и
очереди `listen()`, повторная передача, окна, буферы и congestion
control. В конце — netfilter и nftables. Мы будем смотреть в исходники
ядра 7.0 и проверять каждое утверждение программами, которые гоняют
трафик через loopback и читают состояние сокетов из ядра.

## Зачем ядру сетевой стек

### Задача: доставить байты между программами

Сетевая карта умеет ровно одно: передать кадр (frame) — последовательность
байтов ограниченной длины — другой карте в том же сегменте сети и
принять кадры, адресованные ей. Кадр Ethernet несёт не больше 1500 байтов
полезной нагрузки, может потеряться из-за помехи или переполнения буфера
коммутатора и ничего не знает о программах. Программе же нужно другое:
передать произвольный объём данных конкретной программе на конкретной
машине, возможно, на другом континенте, и быть уверенной, что данные
дошли целиком и в том же порядке.

Между этими двумя уровнями лежит несколько независимых задач, и каждая
решается своим протоколом.

- **Адресация и маршрутизация (routing) между сетями.** Машины находятся
  в разных сегментах, соединённых маршрутизаторами. IP даёт каждому
  интерфейсу адрес и правило: пакет передаётся от маршрутизатора к
  маршрутизатору, пока не достигнет сети получателя. Каждый узел решает
  только, кому отдать пакет дальше.
- **Мультиплексирование.** На машине много программ, и пакет должен
  попасть к нужной. Эту задачу решают порты TCP и UDP: пара «адрес, порт»
  отправителя и такая же пара получателя однозначно определяют сокет.
- **Надёжность и порядок.** IP доставляет пакеты «как получится»: они
  теряются, приходят не по порядку, иногда дважды. TCP нумерует байты,
  подтверждает принятые, повторяет потерянные и собирает поток в
  исходном порядке.
- **Управление скоростью.** Быстрый отправитель может переполнить
  медленного получателя или узкий канал по дороге. TCP ограничивает
  отправку окнами.

Если бы эти задачи решала каждая программа сама, каждая содержала бы
свой TCP, а доступ к карте пришлось бы как-то делить между ними. Ядро
делает это один раз для всех.

### Уровни и инкапсуляция

Протоколы стека расположены уровнями, и каждый уровень пользуется
услугами нижнего, ничего не зная о его устройстве. TCP не знает, через
Ethernet или Wi-Fi идут его сегменты; IP не знает, чьи данные он везёт.
Технически это выражается в инкапсуляции: каждый уровень при отправке
дописывает перед данными свой заголовок, а при приёме снимает его и
передаёт остаток выше.

```text
  приложение:                                     [ данные            ]
  TCP:                               [TCP 20-60 B][ данные            ]
  IP:                     [IP 20-60 B][TCP       ][ данные            ]
  Ethernet:   [Eth 14 B]  [IP        ][TCP       ][ данные            ][FCS 4 B]
```

Из этой картины следуют два требования к представлению пакета в ядре,
к которым мы вернёмся при разборе `sk_buff`. Первое: заголовки
добавляются спереди, по одному, разными уровнями. Если бы каждый уровень
выделял новый буфер и копировал туда свой заголовок и все данные, пакет
копировался бы на каждом уровне. Поэтому буфер выделяется сразу с запасом
места спереди (headroom), и уровни пишут заголовки в этот запас. Второе:
при приёме уровни снимают заголовки, и это тоже не должно требовать
копирования: достаточно сдвинуть указатель начала данных.

Отдельно скажем о размерах. Максимальный размер IP-пакета, который
пропускает канал без фрагментации, называется MTU (Maximum Transmission
Unit): 1500 байтов для Ethernet, 65536 для loopback. TCP выбирает размер
сегмента так, чтобы сегмент с заголовками TCP и IP поместился в MTU; этот
размер данных называется MSS (Maximum Segment Size). Для Ethernet MSS
равен 1500 − 20 − 20 = 1460 байтов, а если в сегментах есть опция
timestamps, ещё на 12 меньше.

### Почему стек живёт в ядре

Можно представить себе устройство, при котором ядро только раздаёт
кадры, а протоколы работают в библиотеке внутри каждого процесса. Такие
системы существуют (DPDK, user space TCP-стеки), но в Linux стек в ядре,
и на это есть причины.

- **Мультиплексирование требует единого владельца.** Пришедший пакет
  нужно отдать одному из тысяч сокетов разных процессов. Решать, кому
  он принадлежит, может только тот, кто видит все сокеты, то есть ядро.
  Иначе процессы видели бы чужой трафик.
- **Соединение живёт дольше процесса.** Когда процесс закрывает сокет и
  завершается, TCP ещё должен доставить остаток данных из буфера
  отправки, обменяться сегментами FIN и выждать состояние TIME_WAIT.
  Состояние соединения поэтому принадлежит ядру, а не процессу.
- **Таймеры и ответы без участия процесса.** TCP отвечает
  подтверждениями (ACK), повторяет потерянные сегменты по таймеру (timer),
  отвечает на установление соединения, пока процесс спит или занят. Ядро
  делает это в softirq и в обработчиках таймеров, не будя процесс.
- **Безопасность и права.** Порты ниже 1024, сырые сокеты, межсетевой
  экран — всё это проверяется в одном месте.
- **Общие ресурсы.** Память под буферы сокетов, очередь передачи
  устройства, полоса канала делятся между всеми программами, и ядро
  следит за справедливостью дележа.

Цена этого устройства — накладные расходы на системные вызовы и
копирование данных между user space и ядром. Значительная часть
эволюции стека посвящена тому, чтобы эти расходы уменьшить, сохранив
устройство с ядром в центре. NAPI сокращает число прерываний на приёме;
GRO и GSO позволяют стеку обрабатывать один большой пакет вместо десятков
маленьких; `sendfile()` и флаг `MSG_ZEROCOPY` у `send()` передают в сеть
страницы, не копируя их в буферы ядра; `io_uring` (см. главу 16)
сокращает число системных вызовов; XDP позволяет программе BPF решить
судьбу пакета прямо в драйвере, до того как стек потратит на него хоть
что-то. NAPI, GRO, GSO и XDP мы разберём в разделах о пути пакета.

## Сокеты в ядре

### От `socket(2)` до file descriptor

Сокет (socket) — конечная точка сетевого обмена, как её видит программа.
Программа создаёт его вызовом `socket(domain, type, protocol)`: `domain`
выбирает семейство адресов (`AF_INET` — IPv4, `AF_INET6`, `AF_UNIX`,
`AF_PACKET`, `AF_NETLINK`...), `type` — семантику (`SOCK_STREAM` — поток
байтов, `SOCK_DGRAM` — датаграммы, `SOCK_RAW` — сырые пакеты IP), а
`protocol` уточняет протокол, если в семействе их несколько для одного
типа; ноль означает «протокол по умолчанию». Результат — обычный file
descriptor: с ним работают `read()`, `write()`, `close()`, `poll()`,
`epoll` (см. главу 16). Посмотрим, как ядро этого добивается.

```c
// linux: net/socket.c
int __sys_socket(int family, int type, int protocol)
{
	struct socket *sock;
	int flags;

	sock = __sys_socket_create(family, type,
				   update_socket_protocol(family, type, protocol));
	if (IS_ERR(sock))
		return PTR_ERR(sock);

	flags = type & ~SOCK_TYPE_MASK;
	if (SOCK_NONBLOCK != O_NONBLOCK && (flags & SOCK_NONBLOCK))
		flags = (flags & ~SOCK_NONBLOCK) | O_NONBLOCK;

	return sock_map_fd(sock, flags & (O_CLOEXEC | O_NONBLOCK));
}

SYSCALL_DEFINE3(socket, int, family, int, type, int, protocol)
{
	return __sys_socket(family, type, protocol);
}
```

- Обработчик системного вызова делает две вещи: создаёт объект сокета
  (`__sys_socket_create()`, внутри — `sock_create()`) и привязывает его к
  новому file descriptor (`sock_map_fd()`).
- `update_socket_protocol()` — пустая функция-заглушка, к которой может
  прицепиться программа BPF и подменить протокол (так, например, обычные
  TCP-сокеты прозрачно превращают в MPTCP). Без BPF она возвращает
  `protocol` как есть.
- Старшие биты `type` — не тип, а флаги `SOCK_NONBLOCK` и `SOCK_CLOEXEC`;
  их вырезают маской и превращают в флаги файла `O_NONBLOCK` и
  `O_CLOEXEC`. Это позволяет создать неблокирующий сокет одним вызовом,
  без последующего `fcntl()`.

Связь с файловой системой устроена так же, как у pipe (см. главу 13):
сокет — это inode в псевдофайловой системе sockfs, которая нигде не
смонтирована и видна только через file descriptor.

```c
// linux: net/socket.c
struct socket *sock_alloc(void)
{
	struct inode *inode;
	struct socket *sock;

	inode = new_inode_pseudo(sock_mnt->mnt_sb);
	if (!inode)
		return NULL;

	sock = SOCKET_I(inode);

	inode->i_ino = get_next_ino();
	inode->i_mode = S_IFSOCK | S_IRWXUGO;
```

`new_inode_pseudo()` выделяет inode в суперблоке sockfs, и сразу за ним
`SOCKET_I()` получает из inode указатель на `struct socket`. Это не поиск
и не отдельное выделение: inode sockfs выделяется внутри большей
структуры `struct socket_alloc`, где `struct socket` и `struct inode`
лежат рядом, и `SOCKET_I()` — это `container_of()`. Номер inode берётся
из общего счётчика `get_next_ino()`, тип — `S_IFSOCK`. Затем
`sock_alloc_file()` создаёт `struct file` с таблицей `socket_file_ops`,
записывает указатель на сокет в `file->private_data`, и `sock_map_fd()`
устанавливает файл в таблицу file descriptor процесса. Таблица
`socket_file_ops` переадресует файловые операции сокету: `read_iter`
превращается в `sock_recvmsg()`, `write_iter` — в `sock_sendmsg()`,
`poll` — в `sock->ops->poll`, `release` (последний `close()`) — в
`sock_close()`.

### `struct socket` и `struct sock`: два уровня

```c
// linux: include/linux/net.h
struct socket {
	socket_state		state;

	short			type;

	unsigned long		flags;

	struct file		*file;
	struct sock		*sk;
	const struct proto_ops	*ops; /* Might change with IPV6_ADDRFORM or MPTCP. */

	struct socket_wq	wq;
};
```

`struct socket` маленькая, и это не случайно. Она — переходник между
файловым миром и сетевым: знает свой файл (`file`), тип сокета (`type`),
состояние на уровне BSD-интерфейса (`state`: `SS_UNCONNECTED`,
`SS_CONNECTING`, `SS_CONNECTED`...), очередь ожидания `wq`, в которой
спят задачи в `recv()`, `accept()`, `poll()`, и два указателя вниз. `ops`
— таблица `struct proto_ops`: реализация системных вызовов сокетного API
для данного семейства и типа (`bind`, `connect`, `accept`, `listen`,
`sendmsg`, `recvmsg`, `poll`, `setsockopt`...). `sk` — указатель на
`struct sock`, сетевое представление сокета.

`struct sock` — большая структура, вокруг которой построен весь стек.
Её главная особенность: она существует независимо от файла. Входящее
соединение, которое ещё не забрали `accept()`, — это уже `struct sock`
со всем состоянием TCP, но без `struct socket` и без файла. Соединение
после `close()`, дожидающееся подтверждения FIN, — тоже `struct sock`
без файла. Пакеты приходят к `struct sock`, таймеры TCP работают с
`struct sock`. Посмотрим на её поля, относящиеся к приёму и передаче.

```c
// linux: include/net/sock.h
struct sock {
	/*
	 * Now struct inet_timewait_sock also uses sock_common, so please just
	 * don't add nothing before this first member (__sk_common) --acme
	 */
	struct sock_common	__sk_common;
...
	atomic_t		sk_drops;
	__s32			sk_peek_off;
	struct sk_buff_head	sk_error_queue;
	struct sk_buff_head	sk_receive_queue;
...
	struct {
		atomic_t	rmem_alloc;
		int		len;
		struct sk_buff	*head;
		struct sk_buff	*tail;
	} sk_backlog;
#define sk_rmem_alloc sk_backlog.rmem_alloc
...
	int			sk_rcvbuf;
...
	void			(*sk_data_ready)(struct sock *sk);
...
	socket_lock_t		sk_lock;
...
	int			sk_wmem_queued;
	refcount_t		sk_wmem_alloc;
...
	struct sk_buff_head	sk_write_queue;
...
	int			sk_sndbuf;
```

- `__sk_common` — общая часть, которую `struct sock` делит с облегчёнными
  объектами: сокетами в состоянии TIME_WAIT и запросами на соединение
  (о них — в разделе про TCP). В ней лежат адреса и порты обеих сторон
  (`sk_daddr`, `sk_rcv_saddr`, `sk_dport`, `sk_num` — макросы над
  `__sk_common`), семейство, состояние протокола `sk_state`, счётчик
  ссылок, указатель на протокол `sk_prot` и узлы для хеш-таблиц поиска.
  Комментарий требует держать её первой: код, получивший из хеш-таблицы
  указатель на `sock_common`, по состоянию понимает, полный это сокет
  или облегчённый, и приводит указатель к нужному типу.
- `sk_receive_queue` — очередь приёма: список skb с данными, которые
  протокол уже принял и которые ждут `recv()`. `sk_rmem_alloc` — сколько
  памяти занимают skb в этой очереди, `sk_rcvbuf` — предел. Когда
  `sk_rmem_alloc` превышает `sk_rcvbuf`, новые данные не принимаются: UDP
  отбрасывает датаграмму и увеличивает `sk_drops`, TCP закрывает окно.
- `sk_backlog` — вторая очередь приёма, особая. Пакеты приходят в
  softirq, а в этот момент сокетом может владеть процесс, выполняющий
  `recv()` или `send()`. Пакет нельзя обработать параллельно с
  процессом, и softirq не может ждать. Поэтому пакет откладывается в
  `sk_backlog`, а процесс, отпуская сокет в `release_sock()`, сам
  обрабатывает всё, что накопилось.
- `sk_lock` — блокировка (lock) сокета, необычная: это spinlock плюс флаг
  «сокетом владеет процесс». Процесс берёт её через `lock_sock()` и может
  при этом спать; softirq берёт только spinlock и проверяет флаг через
  `sock_owned_by_user()`. Мы увидим это в `tcp_v4_rcv()`.
- `sk_data_ready` — функция, которую протокол вызывает, когда в очереди
  приёма появились данные. По умолчанию это `sock_def_readable()`: она
  будит задачи в очереди ожидания сокета.
- `sk_write_queue`, `sk_wmem_queued`, `sk_sndbuf` — очередь отправки,
  сколько памяти в ней занято и предел. Когда предел достигнут, `send()`
  блокируется или возвращает `EAGAIN`. `sk_wmem_alloc` считает память skb,
  которые уже ушли в нижние уровни (в qdisc, в драйвер), но ещё не
  освобождены.

### Семейства и протоколы: `inet_create()`

Кто решает, какие `proto_ops` и какой протокол получит новый сокет? Это
двухступенчатый выбор. Первая ступень — семейство: `__sock_create()`
находит в массиве `net_families[]` структуру `net_proto_family`,
зарегистрированную для `family`, и вызывает её метод `create`.

```c
// linux: net/socket.c
#ifdef CONFIG_MODULES
	/* Attempt to load a protocol module if the find failed.
	 *
	 * 12/09/1996 Marcin: But! this makes REALLY only sense, if the user
	 * requested real, full-featured networking support upon configuration.
	 * Otherwise module support will break!
	 */
	if (rcu_access_pointer(net_families[family]) == NULL)
		request_module("net-pf-%d", family);
#endif

	rcu_read_lock();
	pf = rcu_dereference(net_families[family]);
	err = -EAFNOSUPPORT;
	if (!pf)
		goto out_release;
...
	err = pf->create(net, sock, protocol, kern);
```

Если семейство не зарегистрировано, ядро просит `modprobe` загрузить
модуль с псевдонимом `net-pf-N` (механизм `request_module()` разобран в
главе 20): так при первом `socket(AF_BLUETOOTH, ...)` подгружается
`bluetooth.ko`. Для `AF_INET` метод `create` — это `inet_create()`, и в
нём вторая ступень: выбор протокола внутри семейства. IPv4 хранит
доступные протоколы в списках `inetsw[тип]`, заполненных при загрузке из
массива `inetsw_array`:

```c
// linux: net/ipv4/af_inet.c
static struct inet_protosw inetsw_array[] =
{
	{
		.type =       SOCK_STREAM,
		.protocol =   IPPROTO_TCP,
		.prot =       &tcp_prot,
		.ops =        &inet_stream_ops,
		.flags =      INET_PROTOSW_PERMANENT |
			      INET_PROTOSW_ICSK,
	},

	{
		.type =       SOCK_DGRAM,
		.protocol =   IPPROTO_UDP,
		.prot =       &udp_prot,
		.ops =        &inet_dgram_ops,
		.flags =      INET_PROTOSW_PERMANENT,
       },
...
};
```

Каждая запись связывает пару «тип, протокол» с двумя таблицами операций,
и здесь видна архитектура стека. `ops` (`inet_stream_ops`) — это
`proto_ops` уровня `struct socket`: общая для всех потоковых протоколов
IPv4 реализация сокетного API, которая проверяет аргументы и состояние и
передаёт работу дальше. `prot` (`tcp_prot`) — это `struct proto` уровня
`struct sock`: реализация конкретного протокола (`tcp_v4_connect`,
`tcp_sendmsg`, `tcp_recvmsg`, `tcp_close`...), а также размер объекта и
slab-кэш, из которого его выделять. Флаг `INET_PROTOSW_ICSK` говорит, что
протокол ориентирован на соединения и использует общий код
`inet_connection_sock` (очередь `accept`, таймеры повторной передачи);
им пользуются TCP и MPTCP (третий такой протокол, DCCP, удалён из
ядра в версии 6.16).

Цепочку вызовов `send()` на TCP-сокете теперь можно прочитать
целиком: `sock_sendmsg()` вызывает `sock->ops->sendmsg`, то есть
`inet_sendmsg()`, а та — `sk->sk_prot->sendmsg`, то есть `tcp_sendmsg()`.

```c
// linux: net/ipv4/af_inet.c
int inet_sendmsg(struct socket *sock, struct msghdr *msg, size_t size)
{
	struct sock *sk = sock->sk;

	if (unlikely(inet_send_prepare(sk)))
		return -EAGAIN;

	return INDIRECT_CALL_2(sk->sk_prot->sendmsg, tcp_sendmsg, udp_sendmsg,
			       sk, msg, size);
}
```

Макрос `INDIRECT_CALL_2` — оптимизация против Spectre-защиты retpoline:
косвенный вызов через указатель на функцию стал дорогим, поэтому макрос
сначала сравнивает указатель с двумя самыми вероятными целями и, если
совпало, вызывает их прямым вызовом. Такие макросы встречаются по всему
горячему пути стека.

Вернёмся в `inet_create()`. После поиска записи в `inetsw` функция
проверяет права для сырых сокетов, выделяет `struct sock` и заполняет её
поля:

```c
// linux: net/ipv4/af_inet.c
	err = -EPERM;
	if (sock->type == SOCK_RAW && !kern &&
	    !ns_capable(net->user_ns, CAP_NET_RAW))
		goto out_rcu_unlock;

	sock->ops = answer->ops;
	answer_prot = answer->prot;
	answer_flags = answer->flags;
	rcu_read_unlock();

	WARN_ON(!answer_prot->slab);

	err = -ENOMEM;
	sk = sk_alloc(net, PF_INET, GFP_KERNEL, answer_prot, kern);
	if (!sk)
		goto out;
...
	sock_init_data(sock, sk);

	sk->sk_destruct	   = inet_sock_destruct;
	sk->sk_protocol	   = protocol;
	sk->sk_backlog_rcv = sk->sk_prot->backlog_rcv;
```

- Сырой сокет (`SOCK_RAW`) позволяет формировать и читать IP-пакеты
  целиком, поэтому требует capability `CAP_NET_RAW` в user namespace,
  которому принадлежит network namespace сокета (подробнее о
  capabilities — в главе 22, о namespace — в главе 23).
- `sk_alloc()` выделяет объект из slab-кэша протокола
  (`answer_prot->slab`) размером `tcp_prot.obj_size`, то есть сразу
  целый `struct tcp_sock`, а не только `struct sock`. Почему так можно —
  в следующем подразделе.
- `sock_init_data()` связывает два уровня: `sk->sk_socket = sock`,
  `sock->sk = sk`, ставит `sk_data_ready = sock_def_readable`, берёт
  размеры буферов из `rmem_default` и `wmem_default`.
- `sk_backlog_rcv` — функция, которой будут обработаны пакеты из
  `sk_backlog`; для TCP это `tcp_v4_do_rcv()`.

В конце `inet_create()` вызывает `sk->sk_prot->init`, для TCP —
`tcp_v4_init_sock()`: она инициализирует очереди и таймеры TCP,
начальное окно перегрузки и, что важно для нас дальше, задаёт размеры
буферов из sysctl `tcp_rmem` и `tcp_wmem` (их средние значения).

### Иерархия: `inet_sock`, `inet_connection_sock`, `tcp_sock`

Ядро написано на C, но структуры сокетов образуют иерархию наследования,
построенную на одном правиле: структура-«потомок» содержит «предка»
первым полем.

```c
// linux: include/net/inet_sock.h
struct inet_sock {
	/* sk and pinet6 has to be the first two members of inet_sock */
	struct sock		sk;
```

```c
// linux: include/net/inet_connection_sock.h
struct inet_connection_sock {
	/* inet_sock has to be the first member! */
	struct inet_sock	  icsk_inet;
	struct request_sock_queue icsk_accept_queue;
```

```c
// linux: include/linux/tcp.h
struct tcp_sock {
...
	/* inet_connection_sock has to be the first member of tcp_sock */
	struct inet_connection_sock	inet_conn;
```

Получается матрёшка: `tcp_sock` начинается с `inet_connection_sock`, та
— с `inet_sock`, та — с `struct sock`. Адрес объекта у всех четырёх
одинаков, поэтому указатель `struct sock *sk` можно привести к любому
уровню: `inet_sk(sk)`, `inet_csk(sk)`, `tcp_sk(sk)` — это просто
приведения типа. Общий код стека работает с `struct sock`, код IP — с
`inet_sock` (адреса, TTL, опции IP), код «протоколов с соединением» — с
`inet_connection_sock` (очередь `accept`, таймеры повторной передачи и
отложенного подтверждения, указатель на алгоритм congestion control
`icsk_ca_ops`), код TCP — с `tcp_sock` (номера последовательности, окна,
очередь повторной передачи, оценки RTT). Именно поэтому `sk_alloc()`
выделяет сразу полный объект нужного размера.

### Хеш-таблицы: как пакет находит свой сокет

Когда TCP-сегмент приходит на машину, ядро должно найти его сокет
среди, возможно, миллиона соединений. Для этого все TCP-сокеты лежат в
хеш-таблицах, описанных структурой `inet_hashinfo`:

```c
// linux: include/net/inet_hashtables.h
struct inet_hashinfo {
	/* This is for sockets with full identity only.  Sockets here will
	 * always be without wildcards and will have the following invariant:
	 *
	 *          TCP_ESTABLISHED <= sk->sk_state < TCP_CLOSE
	 *
	 */
	struct inet_ehash_bucket	*ehash;
	spinlock_t			*ehash_locks;
	unsigned int			ehash_mask;
	unsigned int			ehash_locks_mask;
...
	/* This bind table is hashed by local port */
	struct inet_bind_hashbucket	*bhash;
...
	/* The 2nd listener table hashed by local port and address */
	unsigned int			lhash2_mask;
	struct inet_listen_hashbucket	*lhash2;
```

- `ehash` (established hash) — сокеты с полной идентичностью: известны
  оба адреса и оба порта. Ключ — четвёрка (адрес и порт отправителя,
  адрес и порт получателя). Сюда попадают установленные соединения, а
  также соединения в процессе установления и закрытия, включая
  облегчённые объекты TIME_WAIT и запросы на соединение.
- `lhash2` (listening hash) — слушающие сокеты, у которых известен только
  локальный порт и, возможно, локальный адрес (или `INADDR_ANY`).
- `bhash` и `bhash2` — таблицы занятых локальных портов. Их использует не
  приём, а `bind()` и `connect()`: проверить, свободен ли порт, и выбрать
  эфемерный порт для исходящего соединения.

Поиск для входящего сегмента — двухшаговый:

```c
// linux: include/net/inet_hashtables.h
static inline struct sock *__inet_lookup(struct net *net,
					 struct sk_buff *skb, int doff,
					 const __be32 saddr, const __be16 sport,
					 const __be32 daddr, const __be16 dport,
					 const int dif, const int sdif,
					 bool *refcounted)
{
	u16 hnum = ntohs(dport);
	struct sock *sk;

	sk = __inet_lookup_established(net, saddr, sport,
				       daddr, hnum, dif, sdif);
	*refcounted = true;
	if (sk)
		return sk;
	*refcounted = false;
	return __inet_lookup_listener(net, skb, doff, saddr,
				      sport, daddr, hnum, dif, sdif);
}
```

Сначала точное совпадение по четвёрке в `ehash`: это сегменты
существующих соединений, подавляющее большинство трафика. Если ничего
не нашлось, сегмент может быть началом нового соединения, и поиск идёт
среди слушающих сокетов по локальному адресу и порту. Важная деталь —
флаг `refcounted`: найденный в `ehash` сокет возвращается со взятой ссылкой,
а слушающий — без неё. Слушающие сокеты освобождаются через RCU (см.
главу 12), и пока softirq находится внутри `rcu_read_lock()`, объект не
исчезнет; ссылка была бы лишней атомарной операцией на сокете, который
делят все входящие соединения. Если не найден никто, TCP отвечает
сегментом RST, а UDP — ICMP-сообщением «port unreachable».

### Сокет на практике

Проверим всё сказанное программой. Она создаёт TCP-сокет, смотрит на его
file descriptor через `fstat()` и `/proc/self/fd`, читает опции, которые
выбрал `inet_create()`, проверяет удвоение `SO_RCVBUF`, затем
привязывает сокет к `127.0.0.1`, переводит в `LISTEN` и находит его
строку в `/proc/net/tcp` по номеру inode.

```c
{{#include ../../examples/21-networking/sockfd.c:main}}
```

```text
$ make -C examples/21-networking build/sockfd
$ examples/21-networking/build/sockfd
fd 3 -> socket:[1552606], S_ISSOCK=1, st_ino=1552606, st_dev=10
SO_DOMAIN=2 (AF_INET=2) SO_TYPE=1 (SOCK_STREAM=1) SO_PROTOCOL=6 (IPPROTO_TCP=6)
default SO_RCVBUF=131072 SO_SNDBUF=16384
setsockopt(SO_RCVBUF, 10000) -> getsockopt = 20000
listening on 127.0.0.1:49193 (hex port C029)
/proc/net/tcp: local=0100007F:C029 remote=00000000:0000 st=0A inode=1552606
```

Разберём вывод по строкам.

- Ссылка `/proc/self/fd/3` указывает на `socket:[1552606]` — так
  выглядит путь файла из sockfs, у которого нет имени в дереве каталогов.
  Число в скобках — номер inode из `get_next_ino()`, и его же вернул
  `fstat()` вместе с типом `S_IFSOCK`.
- Мы передали `protocol = 0`, и `inet_create()` выбрал первый подходящий
  протокол из `inetsw[SOCK_STREAM]` — TCP (6).
- Размеры буферов по умолчанию для TCP — средние значения sysctl
  `net.ipv4.tcp_rmem` и `tcp_wmem` (`4096 131072 33554432` и
  `4096 16384 4194304` на этой машине), их поставил `tcp_v4_init_sock()`.
- Мы попросили буфер приёма 10000 байтов и получили 20000. Ядро удваивает
  запрошенное значение, и комментарий в `__sock_set_rcvbuf()` объясняет
  почему: программа думает о байтах данных, а предел `sk_rcvbuf`
  сравнивается с памятью, которую занимают skb, включая служебные
  структуры. Сколько эти структуры занимают на самом деле, мы измерим в
  разделе про `sk_buff`.
- `/proc/net/tcp` — текстовый дамп хеш-таблиц TCP. Адрес и порт в нём
  записаны в шестнадцатеричном виде: `0100007F` — это `127.0.0.1` в
  порядке байтов процессора (little-endian), порт — в обычном порядке.
  Состояние `0A` — десятичное 10, `TCP_LISTEN` в перечислении состояний
  ядра. Последняя колонка — тот же номер inode: по нему утилиты `ss` и
  `lsof` связывают сокеты с процессами, просматривая `/proc/*/fd`.

Утилита `ss` получает те же сведения быстрее — через netlink-сокет
семейства `NETLINK_SOCK_DIAG`, без разбора текста:

```text
$ ss -tln
State  Recv-Q Send-Q Local Address:Port  Peer Address:Port
LISTEN 0      512        127.0.0.1:34269      0.0.0.0:*
```

Для слушающего сокета колонки `Recv-Q` и `Send-Q` означают не байты, а
текущую длину очереди `accept` и её максимум. К этой особенности мы
вернёмся в разделе про установление соединения.

## `sk_buff`: пакет в ядре

### Описатель и буфер

Каждый пакет в стеке Linux, от драйвера до сокета, представлен структурой
`struct sk_buff` (socket buffer, сокращённо skb). Важно с самого начала
понимать, что skb — не сам пакет, а описатель пакета. Байты пакета
лежат в отдельном буфере данных, а `struct sk_buff` хранит указатели на
этот буфер и метаданные: какое устройство приняло пакет, какому сокету он
принадлежит, где в буфере начинаются заголовки каждого уровня, какая у
пакета контрольная сумма и метка времени. Такое разделение позволяет
нескольким описателям ссылаться на один буфер (клоны) и позволяет
уровням стека менять «вид» пакета, не трогая байты.

```c
// linux: include/linux/skbuff.h
struct sk_buff {
	union {
		struct {
			/* These two members must be first to match sk_buff_head. */
			struct sk_buff		*next;
			struct sk_buff		*prev;

			union {
				struct net_device	*dev;
...
			};
		};
		struct rb_node		rbnode; /* used in netem, ip4 defrag, and tcp stack */
		struct list_head	list;
		struct llist_node	ll_node;
	};

	struct sock		*sk;
...
	char			cb[48] __aligned(8);
...
	unsigned int		len,
				data_len;
```

- `next` и `prev` — skb почти всегда стоит в какой-то очереди: очереди
  приёма сокета, кольце драйвера, qdisc. Очередь — это `struct
  sk_buff_head`, двусвязный список с длиной и spinlock, и первые два поля
  skb совпадают с ней по расположению, чтобы голова списка могла
  притворяться элементом. Те же байты используются как узел красно-чёрного
  дерева (`rbnode`) там, где skb нужно упорядочить: в очереди повторной
  передачи TCP и в очереди сегментов, пришедших не по порядку.
- `dev` — устройство, через которое пакет пришёл или через которое уйдёт.
- `sk` — сокет-владелец. У исходящего пакета он установлен с самого
  начала, у входящего — после того, как TCP или UDP нашли сокет.
- `cb` — control buffer, 48 байтов личного пространства текущего уровня.
  TCP хранит там `struct tcp_skb_cb` (номера последовательности сегмента,
  флаги, время отправки), IP — опции заголовка. Кто владеет skb сейчас,
  тот и пользуется `cb`, поэтому уровень, передающий skb дальше, не может
  рассчитывать, что содержимое `cb` сохранится.
- `len` — полная длина данных пакета, `data_len` — сколько из них лежит
  не в основном буфере, а во фрагментах (к фрагментам мы придём ниже).

В конце структуры — четыре поля, которые определяют геометрию буфера:

```c
// linux: include/linux/skbuff.h
	__be16			protocol;
	__u16			transport_header;
	__u16			network_header;
	__u16			mac_header;
...
	/* These elements must be at the end, see alloc_skb() for details.  */
	sk_buff_data_t		tail;
	sk_buff_data_t		end;
	unsigned char		*head,
				*data;
	unsigned int		truesize;
	refcount_t		users;
```

### Голова и данные: `head`, `data`, `tail`, `end`

Буфер данных — непрерывный кусок памяти от `head` до `end`. Внутри него
занятая часть — от `data` до `tail`; её длина и есть линейная часть
пакета. Пространство перед `data` называется headroom, после `tail` —
tailroom. На 64-битных машинах `tail` и `end` хранятся не указателями, а
смещениями от `head` (тип `sk_buff_data_t` — это `unsigned int`), что
экономит место; сравнивать их с указателями позволяют функции
`skb_tail_pointer()` и `skb_end_pointer()`.

```text
  head            data                         tail              end
   │               │                            │                 │
   ↓               ↓                            ↓                 ↓
   ┌───────────────┬────────────────────────────┬─────────────────┬──────────────────┐
   │   headroom    │  заголовки + данные (len)  │    tailroom     │ skb_shared_info  │
   └───────────────┴────────────────────────────┴─────────────────┴──────────────────┘
                   ↑ mac_header, network_header, transport_header — смещения от head
```

Сразу за `end` в том же выделении памяти лежит `struct skb_shared_info` —
общая часть буфера, о которой ниже. Поля `mac_header`, `network_header`
и `transport_header` — смещения от `head` до начала заголовков
канального, сетевого и транспортного уровней. Каждый уровень на приёме
записывает своё смещение, прежде чем сдвинуть `data` дальше, поэтому TCP
может получить IP-заголовок через `ip_hdr(skb)`, хотя `data` уже указывает
на TCP-заголовок.

Над этой геометрией определены четыре основные операции. Вот две из них:

```c
// linux: net/core/skbuff.c
void *skb_put(struct sk_buff *skb, unsigned int len)
{
	void *tmp = skb_tail_pointer(skb);
	SKB_LINEAR_ASSERT(skb);
	skb->tail += len;
	skb->len  += len;
	if (unlikely(skb->tail > skb->end))
		skb_over_panic(skb, len, __builtin_return_address(0));
	return tmp;
}
EXPORT_SYMBOL(skb_put);
...
void *skb_push(struct sk_buff *skb, unsigned int len)
{
	skb->data -= len;
	skb->len  += len;
	if (unlikely(skb->data < skb->head))
		skb_under_panic(skb, len, __builtin_return_address(0));
	return skb->data;
}
EXPORT_SYMBOL(skb_push);
```

- `skb_put()` удлиняет данные в конец: сдвигает `tail` на `len` и
  возвращает указатель на начало добавленного места, куда вызывающий
  запишет байты. Так драйвер отмечает, сколько байтов кадра записала
  карта, а протокол — сколько данных пользователя скопировал.
- `skb_push()` удлиняет данные в начало: сдвигает `data` назад и
  возвращает новый `data`, куда уровень запишет свой заголовок. Это и есть
  инкапсуляция при передаче: TCP, IP и Ethernet по очереди делают
  `skb_push()` на размер своего заголовка.
- Ни одна из функций не выделяет память и не копирует данные. Если места
  не хватает, это ошибка программиста, и ядро останавливается с
  диагностикой `skb_over_panic()` или `skb_under_panic()`. Поэтому
  отправитель обязан заранее зарезервировать достаточный headroom.

Парные операции — `skb_pull()`, которая сдвигает `data` вперёд и
укорачивает пакет с начала (снять заголовок при приёме), и
`skb_reserve()`, которая сдвигает и `data`, и `tail` в пустом буфере,
создавая headroom:

```c
// linux: include/linux/skbuff.h
static inline void skb_reserve(struct sk_buff *skb, int len)
{
	skb->data += len;
	skb->tail += len;
}
```

Чтобы увидеть арифметику указателей своими глазами, соберём модуль ядра,
который строит пакет вручную так, как это делает стек: выделяет буфер,
резервирует место под заголовки, кладёт данные, добавляет заголовки UDP,
IP и Ethernet, затем снимает Ethernet-заголовок, как при приёме.

```c
{{#include ../../examples/21-networking/skbdemo.c:build}}
```

```text
$ make -C examples/21-networking modules
# insmod examples/21-networking/skbdemo.ko
# dmesg | grep skbdemo
[4711.203518] skbdemo: alloc_skb(256)     data=0   len=0   tail=0   end=384 truesize=960
[4711.203522] skbdemo: skb_reserve(64)    data=64  len=0   tail=64  end=384 truesize=960
[4711.203526] skbdemo: skb_put(100)       data=64  len=100 tail=164 end=384 truesize=960
[4711.203530] skbdemo: skb_push(udphdr)   data=56  len=108 tail=164 end=384 truesize=960
[4711.203534] skbdemo: skb_push(iphdr)    data=36  len=128 tail=164 end=384 truesize=960
[4711.203538] skbdemo: skb_push(ethhdr)   data=22  len=142 tail=164 end=384 truesize=960
[4711.203542] skbdemo: skb_pull(ETH_HLEN) data=36  len=128 tail=164 end=384 truesize=960
[4711.203546] skbdemo: clone: same head=1 cloned=1 dataref=2
[4711.203549] skbdemo: after kfree_skb(clone): cloned=0 dataref=1
# rmmod skbdemo
```

Все смещения в выводе отсчитаны от `head`. После `skb_reserve(64)`
данные пусты, но начинаются с 64-го байта. `skb_put(100)` сдвинул только
`tail`. Каждый `skb_push()` сдвигал `data` назад на размер заголовка:
8 для UDP, 20 для IP, 14 для Ethernet, — и `len` рос на столько же, а
`tail` не менялся. После всех заголовков осталось 22 байта headroom, и
их хватило. `skb_pull(ETH_HLEN)` вернул `data` на начало IP-заголовка.
Заметим ещё одно: мы просили буфер на 256 байтов, а `end` равен 384.
Откуда лишнее — разберём в подразделе про truesize.

### Нелинейные данные: `skb_shared_info` и фрагменты

Если бы пакет всегда лежал в одном непрерывном буфере, большие пакеты
требовали бы больших непрерывных выделений памяти, а передача файла с
диска (`sendfile()`, `splice()`) требовала бы копирования страниц page
cache в буфер skb. Поэтому данные skb могут состоять из линейной части
(от `data` до `tail`) и массива фрагментов — ссылок на страницы (page)
памяти. Список фрагментов хранится в `struct skb_shared_info` за `end`:

```c
// linux: include/linux/skbuff.h
struct skb_shared_info {
	__u8		flags;
	__u8		meta_len;
	__u8		nr_frags;
	__u8		tx_flags;
	unsigned short	gso_size;
	/* Warning: this field is not always filled in (UFO)! */
	unsigned short	gso_segs;
	struct sk_buff	*frag_list;
...
	atomic_t	dataref;
...
	/* must be last field, see pskb_expand_head() */
	skb_frag_t	frags[MAX_SKB_FRAGS];
};
```

- `frags[]` — до `MAX_SKB_FRAGS` (17 в конфигурации Ubuntu) фрагментов.
  Каждый `skb_frag_t` — это ссылка на память фрагмента, смещение и
  длина. Ссылка имеет тип `netmem_ref`: в ядре 7.0 это не просто
  `struct page *`, а значение, за которым может стоять либо обычная
  страница, либо `struct net_iov` — кусок памяти размером со страницу,
  у которого нет своей `struct page`: импортированный dmabuf (например,
  память GPU, куда карта при devmem TCP пишет данные напрямую, минуя
  оперативную память) или область user space, зарегистрированная через
  `io_uring` для приёма без копирования. Младший бит значения говорит,
  что именно за ним лежит, и код стека обращается к фрагменту через
  функции-помощники из `include/net/netmem.h`, а не разыменовывает
  страницу сам. Сетевая карта умеет собирать кадр при передаче из
  нескольких кусков памяти (scatter-gather DMA), поэтому линейная часть
  может содержать только заголовки, а данные остаются в страницах page cache
  или в страницах, куда их скопировал `send()`. Сумма длин фрагментов —
  это `skb->data_len`.
- `frag_list` — цепочка целых skb, продолжающих этот пакет. Её используют
  сборка IP-фрагментов и GRO.
- `gso_size` и `gso_segs` — для больших пакетов, которые будут нарезаны на
  сегменты размером MSS (GSO, о нём — в разделе про передачу).
- `dataref` — счётчик ссылок на сам буфер данных, отдельный от счётчика
  ссылок `users` на описатель.

Так как `skb_shared_info` лежит в одном выделении с буфером, макрос
`skb_shinfo(skb)` вычисляет её адрес как `skb_end_pointer(skb)`, без
отдельного указателя. Код, которому нужна сплошная область данных
(например, чтобы прочитать заголовок TCP), вызывает `pskb_may_pull(skb,
len)`: если первые `len` байтов уже в линейной части, функция ничего не
делает, иначе переносит недостающее из фрагментов в линейную часть.

### Клоны и копии

TCP держит каждый отправленный сегмент в очереди повторной передачи,
пока получатель его не подтвердит. Но тот же сегмент нужно передать вниз
по стеку, где IP допишет заголовок, qdisc поставит его в очередь, а
драйвер освободит после отправки. Копировать данные ради этого
расточительно. Поэтому TCP передаёт вниз клон: `skb_clone()` выделяет
новый описатель `struct sk_buff`, копирует в него метаданные и
увеличивает `dataref` у общего буфера.

```c
// linux: include/linux/skbuff.h
static inline int skb_cloned(const struct sk_buff *skb)
{
	return skb->cloned &&
	       (atomic_read(&skb_shinfo(skb)->dataref) & SKB_DATAREF_MASK) != 1;
}
```

Флаг `cloned` ставится обоим описателям при клонировании и потом не
снимается, поэтому «клонирован ли буфер сейчас» определяется по счётчику
`dataref`: если других ссылок не осталось, буфер снова принадлежит одному
описателю. Это видно в последних строках вывода `skbdemo`: пока клон жив,
`dataref` равен 2, после `kfree_skb(clone)` — снова 1, и `skb_cloned()`
возвращает 0.

С клонами связано правило: данные клонированного буфера нельзя менять,
ведь их видит другой описатель. Уровень, которому нужно записать в
пакет — например, NAT, переписывающий адрес, — вызывает
`skb_ensure_writable()` или `skb_unclone()`, и та при необходимости
делает собственную копию буфера (`pskb_expand_head()`). Полная копия
описателя вместе с данными — `skb_copy()` — нужна редко. Для TCP есть ещё
оптимизация: skb для данных выделяется из кэша `skbuff_fclone_cache`
сразу парой описателей (fast clone), и `skb_clone()` для первого из них не
обращается к аллокатору вовсе, а берёт второй описатель пары — это ветка
`SKB_FCLONE_ORIG` в `skb_clone()`.

### truesize и учёт памяти сокета

Поле `truesize` — сколько памяти на самом деле занимает пакет: описатель
`struct sk_buff`, буфер данных целиком (с неиспользуемыми headroom и
tailroom), `skb_shared_info` и фрагменты. Именно `truesize`, а не `len`,
прибавляется к `sk_rmem_alloc`, когда skb встаёт в очередь приёма сокета,
и сравнивается с пределом `sk_rcvbuf`. Так ядро учитывает реальную
память, а не полезные байты, и защищается от отправителя, который шлёт
множество крошечных пакетов.

Как вычисляется `truesize` при выделении, видно в
`__finalize_skb_around()`, которую вызывает `__alloc_skb()`:

```c
// linux: net/core/skbuff.c
static inline void __finalize_skb_around(struct sk_buff *skb, void *data,
					 unsigned int size)
{
	struct skb_shared_info *shinfo;

	size -= SKB_DATA_ALIGN(sizeof(struct skb_shared_info));

	/* Assumes caller memset cleared SKB */
	skb->truesize = SKB_TRUESIZE(size);
	refcount_set(&skb->users, 1);
	skb->head = data;
	skb->data = data;
	skb_reset_tail_pointer(skb);
	skb_set_end_offset(skb, size);
```

Сюда `size` приходит уже как фактический размер выделенного объекта, а
не как запрошенный. Аллокатор выдаёт память блоками фиксированных
размеров (см. главу 10), и `kmalloc_reserve()` сообщает, сколько выдано
на самом деле. Из этого размера вычитается место под `skb_shared_info`
(320 байтов после выравнивания), остаток становится областью данных, и
`end` ставится на её конец: всё, что выдал аллокатор, доступно пакету.
`SKB_TRUESIZE(size)` прибавляет к области данных выровненные размеры
`struct sk_buff` (256 байтов) и `skb_shared_info`.

Для маленьких пакетов есть отдельный slab-кэш `skb_small_head_cache` с
объектами по 704 байта: в него помещаются заголовки всех уровней с
запасом, и маленькие буферы не делят обычные кэши kmalloc с остальным
ядром. Отсюда и числа модуля `skbdemo`: 256 запрошенных байтов плюс
`skb_shared_info` помещаются в 704-байтовый объект, область данных
получается 704 − 320 = 384 байта, а `truesize` = 384 + 256 + 320 = 960.

Проверим это из user space. Программа `truesize` отправляет через
loopback UDP-датаграммы самой себе и, не читая их, спрашивает у ядра опцией
`SO_MEMINFO`, сколько памяти занимает очередь приёма: это значение
`sk_rmem_alloc`, сумма `truesize` всех skb в очереди.

```c
{{#include ../../examples/21-networking/truesize.c:main}}
```

```text
$ examples/21-networking/build/truesize
 payload   truesize   overhead
       1        960        959
     100        960        860
    1000       2304       1304
    1472       2304        832
    4000       8448       4448
   16000      16640        640

sk_rcvbuf=212992
sent 2000 one-byte datagrams: queued 221 (212160 bytes of rmem), dropped 1779
```

Первая таблица показывает цену одной датаграммы. Датаграмма с 1 байтом
данных занимает в очереди 960 байтов — это тот же объект из
`skb_small_head_cache`, что у модуля. Датаграммы на 1000 и 1472 байта уже
не помещаются в 704-байтовый объект и получают буфер из `kmalloc-2k`:
2048 + 256 = 2304. Датаграмма на 4000 байтов попадает в блок на 8 КиБ, и
больше половины памяти пропадает зря. Вывод для протоколов поверх UDP:
предел очереди приёма в байтах данных зависит от размера датаграмм, и
мелкие датаграммы расходуют его в сотни раз быстрее.

Вторая часть подтверждает это напрямую. Буфер приёма UDP-сокета по
умолчанию — `net.core.rmem_default`, 212992 байта. Мы отправили 2000
однобайтовых датаграмм, и в очереди осталась 221: 221 × 960 = 212160,
следующая превысила бы `sk_rcvbuf`. Остальные 1779 ядро отбросило, увеличив
`sk_drops`, и отправитель об этом не узнал: `send()` для UDP вернул
успех, ведь датаграмма ушла в сеть, а потерялась уже у получателя. В
полезных данных очередь держала 221 байт при пределе в 212 КиБ.

## Сетевое устройство

### `struct net_device` и `net_device_ops`

Сетевой интерфейс в ядре — объект `struct net_device`. Он не связан с
файлом в `/dev`: сетевые устройства — единственный большой класс
устройств, к которому из user space не обращаются через `open()`. Их
видно по именам (`lo`, `eth0`, `wlan0`) и индексам `ifindex`, ими
управляют через netlink-сокеты (`ip link`, `ip addr`), а в sysfs они
лежат в `/sys/class/net/`. Структура огромна; посмотрим на её начало,
сгруппированное по «горячим» путям:

```c
// linux: include/linux/netdevice.h
struct net_device {
...
	/* TX read-mostly hotpath */
	__cacheline_group_begin(net_device_read_tx);
...
	const struct net_device_ops *netdev_ops;
	const struct header_ops *header_ops;
	struct netdev_queue	*_tx;
...
	unsigned int		real_num_tx_queues;
...
	unsigned int		mtu;
...
	__cacheline_group_end(net_device_read_tx);
...
	/* RX read-mostly hotpath */
	__cacheline_group_begin(net_device_read_rx);
	struct bpf_prog __rcu	*xdp_prog;
	struct list_head	ptype_specific;
	int			ifindex;
	unsigned int		real_num_rx_queues;
	struct netdev_rx_queue	*_rx;
...
	rx_handler_func_t __rcu	*rx_handler;
```

Макросы `__cacheline_group_begin()` и `__cacheline_group_end()`
показывают, как разработчики стека думают о производительности: поля,
которые читаются при каждой передаче пакета, собраны в несколько строк
кэша процессора, чтобы передача одного пакета затрагивала как можно
меньше строк. То же сделано в `struct sock` и `struct tcp_sock`, и
`Documentation/networking/net_cachelines/` описывает раскладку для
каждой из них.

- `netdev_ops` — операции драйвера. Главная — `ndo_start_xmit()`.
- `header_ops` — как построить заголовок канального уровня; для Ethernet
  это `eth_header()`, пишущая MAC-адреса и EtherType.
- `_tx` и `real_num_tx_queues` — массив очередей передачи `struct
  netdev_queue`. У современной карты их столько же, сколько процессоров
  (CPU), и к каждой привязана своя qdisc.
- `_rx` и `real_num_rx_queues` — очереди приёма.
- `mtu` — наибольший размер IP-пакета для этого интерфейса.
- `rx_handler` — перехватчик входящих пакетов для устройств, которые
  «надстраиваются» над другими: мост (bridge), bonding, macvlan, Open
  vSwitch. Если интерфейс включён в мост, все его пакеты уходят в
  обработчик моста, а не в IP.

Таблица операций выглядит так:

```c
// linux: include/linux/netdevice.h
struct net_device_ops {
	int			(*ndo_init)(struct net_device *dev);
	void			(*ndo_uninit)(struct net_device *dev);
	int			(*ndo_open)(struct net_device *dev);
	int			(*ndo_stop)(struct net_device *dev);
	netdev_tx_t		(*ndo_start_xmit)(struct sk_buff *skb,
						  struct net_device *dev);
```

`ndo_open()` вызывается командой `ip link set dev eth0 up`: драйвер
выделяет кольца, запрашивает прерывания, включает NAPI и разрешает приём.
`ndo_stop()` — обратное. `ndo_start_xmit()` получает готовый кадр со
всеми заголовками и должен поставить его в очередь передачи устройства.
Метода «принять пакет» в таблице нет: приём
устроен наоборот, драйвер сам отдаёт пакеты стеку, когда они приходят.

### Кольца дескрипторов

Сетевая карта и драйвер обмениваются пакетами через кольца дескрипторов
(descriptor ring) в оперативной памяти — тот же приём, что у очередей
NVMe в главе 17. Кольцо — массив дескрипторов фиксированного размера
(обычно 256–4096 элементов). Дескриптор приёма содержит физический
(точнее, DMA-) адрес пустого буфера и поле состояния; дескриптор передачи
— адрес и длину куска кадра и флаги.

Приём работает так. При `ndo_open()` драйвер выделяет буферы, отображает
их для DMA и записывает их адреса во все дескрипторы кольца приёма, а
затем сообщает карте, сколько дескрипторов готово, записью в регистр
хвоста. Карта, приняв кадр, берёт очередной дескриптор, пишет кадр по его
адресу через DMA, записывает в дескриптор длину и бит «готово» (у Intel
e1000 это `E1000_RXD_STAT_DD`, descriptor done) и, если прерывания
разрешены, поднимает прерывание. Драйвер проходит по дескрипторам с
битом DD, превращает буферы в skb, кладёт в освободившиеся дескрипторы
новые пустые буферы и снова двигает хвост. Если драйвер не успевает и
пустые дескрипторы кончаются, карта отбрасывает кадры: это потери,
которые видны в счётчиках драйвера (`ethtool -S`) и в колонке `missed`
вывода `ip -s link`.

Передача — зеркально. Драйвер в `ndo_start_xmit()` отображает для DMA
линейную часть skb и каждый фрагмент (`dma_map_single()`,
`skb_frag_dma_map()`), заполняет по дескриптору на кусок и записывает в
регистр хвоста кольца передачи номер следующего свободного дескриптора.
Это сигнал карте: она читает дескрипторы, собирает кадр из кусков,
отправляет его, отмечает дескрипторы выполненными и поднимает
прерывание. Драйвер в обработчике (точнее, в NAPI poll) освобождает
отправленные skb и отображения DMA.

Вот конец `e1000_xmit_frame()`, где кадр отдаётся карте:

```c
// linux: drivers/net/ethernet/intel/e1000/e1000_main.c
		netdev_sent_queue(netdev, skb->len);
		skb_tx_timestamp(skb);

		e1000_tx_queue(adapter, tx_ring, tx_flags, count);
...
		/* Make sure there is space in the ring for the next send. */
		e1000_maybe_stop_tx(netdev, tx_ring, desc_needed);

		if (!netdev_xmit_more() ||
		    netif_xmit_stopped(netdev_get_tx_queue(netdev, 0))) {
			writel(tx_ring->next_to_use, hw->hw_addr + tx_ring->tdt);
		}
```

- `netdev_sent_queue()` сообщает механизму BQL (Byte Queue Limits),
  сколько байтов ушло в кольцо. Зачем это нужно, мы разберём в разделе
  про qdisc.
- `e1000_tx_queue()` заполняет дескрипторы.
- `e1000_maybe_stop_tx()` проверяет, хватит ли места в кольце для
  следующего кадра наихудшего размера, и если нет — вызывает
  `netif_stop_queue()`. Остановленная очередь — сигнал стеку больше не
  вызывать `ndo_start_xmit()`; кадры будут копиться в qdisc. Когда карта
  отправит кадры и место освободится, драйвер вызовет
  `netif_wake_queue()`.
- `writel()` в регистр `tdt` (transmit descriptor tail) — дорогая запись
  в память устройства (MMIO). `netdev_xmit_more()` подсказывает, что стек
  сейчас передаст ещё кадры, и запись можно отложить до последнего из них:
  одна запись в регистр на пачку кадров вместо одной на каждый.

### Многоочередные карты и RSS

Одно кольцо приёма обслуживается одним NAPI-контекстом, а значит, одним
процессором за раз. Для 10–100 Гбит/с одного процессора не хватает,
поэтому современные карты имеют много пар колец, по одной на процессор,
каждую со своим прерыванием MSI-X (см. главу 18). Распределять кадры по
кольцам приёма должна сама карта, причём так, чтобы все пакеты одного
соединения попадали в одно кольцо: иначе пакеты TCP-соединения
обрабатывались бы параллельно на разных процессорах и переупорядочивались.
Механизм называется RSS (Receive Side Scaling): карта вычисляет хеш
(обычно Toeplitz) от адресов и портов пакета, по младшим битам хеша
выбирает запись в таблице перенаправления (indirection table), и запись
указывает номер кольца. Хеш записывается в дескриптор, драйвер переносит
его в `skb->hash`, и стек использует его дальше, не вычисляя заново.

Для передачи выбор очереди делает ядро (`netdev_core_pick_tx()`): по
умолчанию по хешу потока, а с XPS (Transmit Packet Steering) — по
процессору, на котором работает отправитель, чтобы завершение передачи
обрабатывалось там же.

### Loopback

Интерфейс `lo` — программное устройство без колец и прерываний.
Его `ndo_start_xmit()` сразу превращает исходящий пакет во входящий:

```c
// linux: drivers/net/loopback.c
static netdev_tx_t loopback_xmit(struct sk_buff *skb,
				 struct net_device *dev)
{
	int len;

	skb_tx_timestamp(skb);

	/* do not fool net_timestamp_check() with various clock bases */
	skb_clear_tstamp(skb);

	skb_orphan(skb);

	/* Before queueing this packet to __netif_rx(),
	 * make sure dst is refcounted.
	 */
	skb_dst_force(skb);

	skb->protocol = eth_type_trans(skb, dev);

	len = skb->len;
	if (likely(__netif_rx(skb) == NET_RX_SUCCESS))
		dev_lstats_add(dev, len);

	return NETDEV_TX_OK;
}
```

- `skb_orphan()` отвязывает skb от сокета-отправителя: вызывает
  деструктор, который вычитает `truesize` из `sk_wmem_alloc`
  отправителя. Для настоящей карты это происходит после отправки, а здесь
  пакет «отправлен» немедленно. Получатель потом привяжет skb к своему
  сокету.
- `eth_type_trans()` делает то же, что драйвер настоящей карты при
  приёме: снимает 14-байтовый заголовок канального уровня (у loopback он
  тоже есть, с нулевыми MAC-адресами), определяет тип пакета (свой,
  широковещательный, чужой) и возвращает EtherType, который ляжет в
  `skb->protocol`.
- `__netif_rx()` ставит skb в per-CPU очередь `input_pkt_queue` текущего
  процессора и планирует её обработку в softirq `NET_RX`. Как именно — в
  следующем разделе.

Поэтому всё, что мы проверяем через loopback, проходит настоящий стек
целиком — TCP, IP, netfilter, qdisc и путь приёма с softirq, — кроме
драйвера и карты. Посмотрим на интерфейс командой `ip`:

```text
$ ip -s link show lo
1: lo: <LOOPBACK,UP,LOWER_UP> mtu 65536 qdisc noqueue state UNKNOWN mode DEFAULT group default qlen 1000
    link/loopback 00:00:00:00:00:00 brd 00:00:00:00:00:00
    RX:  bytes packets errors dropped  missed   mcast
    1165708171  583221      0       0       0       0
    TX:  bytes packets errors dropped carrier collsns
    1165708171  583221      0       0       0       0
$ cat /sys/class/net/lo/type /sys/class/net/lo/mtu
772
65536
```

MTU loopback — 64 КиБ: кадры не идут по проводу, и чем крупнее пакет,
тем меньше работы на байт. Тип 772 — `ARPHRD_LOOPBACK`. Отправлено и
принято поровну: каждый пакет, ушедший в `lo`, из него же и пришёл. qdisc
у `lo` — `noqueue`: у устройства нет очереди, и `dev_queue_xmit()`
вызывает драйвер напрямую, мы увидим эту ветку в коде.

## Путь пакета на приём

### От прерывания к NAPI

В главе 18 мы видели, что при очень частых событиях прерывания становятся
дороже опроса: на 10 Гбит/с кадры минимального размера приходят каждые
67 наносекунд, и если на каждый поднимать прерывание, процессор не будет
делать ничего, кроме входа в обработчик и выхода из него. Хуже того,
возникает livelock: процессор полностью занят приёмом прерываний, и
обработать сами пакеты, тем более доставить их программам, не успевает.
NAPI решает это так: прерывание лишь сообщает «пакеты есть», после чего
драйвер запрещает прерывания от этой очереди и переходит в режим опроса;
пока опрос находит пакеты, прерывания остаются выключены, и только когда
кольцо опустело, драйвер включает их снова. При низкой нагрузке это
работает как обычный приём по прерываниям, при высокой — как опрос с
нулевыми накладными расходами на прерывания.

Каждой очереди приёма драйвер ставит в соответствие `struct napi_struct`:

```c
// linux: include/linux/netdevice.h
struct napi_struct {
	/* This field should be first or softnet_data.backlog needs tweaks. */
	unsigned long		state;
	/* The poll_list must only be managed by the entity which
	 * changes the state of the NAPI_STATE_SCHED bit.  This means
	 * whoever atomically sets that bit can add this napi_struct
	 * to the per-CPU poll_list, and whoever clears that bit
	 * can remove from the list right before clearing the bit.
	 */
	struct list_head	poll_list;

	int			weight;
	u32			defer_hard_irqs_count;
	int			(*poll)(struct napi_struct *, int);
```

- `state` — биты состояния; главный — `NAPI_STATE_SCHED`: «контекст
  запланирован на опрос». Тот, кто атомарно установил этот бит, и только
  он, добавляет контекст в список опроса процессора; это исключает
  двойное планирование.
- `poll_list` — узел в per-CPU списке контекстов, ждущих опроса.
- `weight` — сколько пакетов драйвер может обработать за один вызов
  `poll`, обычно `NAPI_POLL_WEIGHT` = 64.
- `poll` — метод драйвера.

Вот обработчик прерывания драйвера Intel e1000 — классический пример NAPI:

```c
// linux: drivers/net/ethernet/intel/e1000/e1000_main.c
static irqreturn_t e1000_intr(int irq, void *data)
{
	struct net_device *netdev = data;
	struct e1000_adapter *adapter = netdev_priv(netdev);
	struct e1000_hw *hw = &adapter->hw;
	u32 icr = er32(ICR);

	if (unlikely((!icr)))
		return IRQ_NONE;  /* Not our interrupt */
...
	/* disable interrupts, without the synchronize_irq bit */
	ew32(IMC, ~0);
	E1000_WRITE_FLUSH();

	if (likely(napi_schedule_prep(&adapter->napi))) {
		adapter->total_tx_bytes = 0;
		adapter->total_tx_packets = 0;
		adapter->total_rx_bytes = 0;
		adapter->total_rx_packets = 0;
		__napi_schedule(&adapter->napi);
	} else {
```

- Чтение регистра причины прерывания `ICR` одновременно сбрасывает его.
  Ноль означает, что прерывание не наше — линия может быть разделяемой, и
  обработчик честно отвечает `IRQ_NONE` (см. главу 18).
- Запись всех единиц в `IMC` (Interrupt Mask Clear) запрещает все
  прерывания карты. С этого момента карта будет принимать кадры в кольцо
  молча.
- `napi_schedule_prep()` атомарно ставит `NAPI_STATE_SCHED`, и если бит
  был сброшен, `__napi_schedule()` ставит контекст в очередь на опрос.
  Больше обработчик ничего не делает: ни одного пакета он не трогает.

`__napi_schedule()` добирается до `____napi_schedule()`:

```c
// linux: net/core/dev.c
static inline void ____napi_schedule(struct softnet_data *sd,
				     struct napi_struct *napi)
{
	struct task_struct *thread;

	lockdep_assert_irqs_disabled();

	if (test_bit(NAPI_STATE_THREADED, &napi->state)) {
...
		thread = READ_ONCE(napi->thread);
		if (thread) {
...
			set_bit(NAPI_STATE_SCHED_THREADED, &napi->state);
			wake_up_process(thread);
			return;
		}
	}

use_local_napi:
	DEBUG_NET_WARN_ON_ONCE(!list_empty(&napi->poll_list));
	list_add_tail(&napi->poll_list, &sd->poll_list);
	WRITE_ONCE(napi->list_owner, smp_processor_id());
	/* If not called from net_rx_action()
	 * we have to raise NET_RX_SOFTIRQ.
	 */
	if (!sd->in_net_rx_action)
		raise_softirq_irqoff(NET_RX_SOFTIRQ);
}
```

- `sd` — `struct softnet_data` текущего процессора: per-CPU структура,
  в которой живёт всё состояние приёма и передачи этого процессора —
  список `poll_list`, очередь `input_pkt_queue` для loopback и RPS,
  очередь qdisc на передачу, статистика.
- Обычный случай — последние строки: контекст добавляется в хвост
  `sd->poll_list`, и поднимается softirq `NET_RX`. Softirq выполнится на
  этом же процессоре при выходе из прерывания (см. главу 18). Отсюда
  важное следствие: пакеты из очереди обрабатываются на том процессоре,
  куда пришло её прерывание, поэтому affinity прерываний сетевой карты
  определяет, какие процессоры заняты сетью.
- Ветка `NAPI_STATE_THREADED` — threaded NAPI: вместо softirq опрос
  выполняет отдельный поток ядра `napi/<устройство>-<id>`, который
  планировщик (scheduler) может перенести на другой процессор и которому
  можно задать приоритет. Включается записью в
  `/sys/class/net/<устройство>/threaded`.

### `net_rx_action()`: бюджет softirq

Обработчик softirq `NET_RX` — `net_rx_action()`. Он обходит список
контекстов этого процессора и вызывает их `poll`, но ограничивает себя
бюджетом, чтобы приём не занял процессор целиком.

```c
// linux: net/core/dev.c
static __latent_entropy void net_rx_action(void)
{
	struct softnet_data *sd = this_cpu_ptr(&softnet_data);
	unsigned long time_limit = jiffies +
		usecs_to_jiffies(READ_ONCE(net_hotdata.netdev_budget_usecs));
	struct bpf_net_context __bpf_net_ctx, *bpf_net_ctx;
	int budget = READ_ONCE(net_hotdata.netdev_budget);
	LIST_HEAD(list);
	LIST_HEAD(repoll);
...
	for (;;) {
		struct napi_struct *n;
...
		n = list_first_entry(&list, struct napi_struct, poll_list);
		budget -= napi_poll(n, &repoll);

		/* If softirq window is exhausted then punt.
		 * Allow this to run for 2 jiffies since which will allow
		 * an average latency of 1.5/HZ.
		 */
		if (unlikely(budget <= 0 ||
			     time_after_eq(jiffies, time_limit))) {
			/* Pairs with READ_ONCE() in softnet_seq_show() */
			WRITE_ONCE(sd->time_squeeze, sd->time_squeeze + 1);
			break;
		}
	}

	local_irq_disable();

	list_splice_tail_init(&sd->poll_list, &list);
	list_splice_tail(&repoll, &list);
	list_splice(&list, &sd->poll_list);
	if (!list_empty(&sd->poll_list))
		__raise_softirq_irqoff(NET_RX_SOFTIRQ);
```

Лимитов два, и значения по умолчанию заданы в `net_hotdata`:

```c
// linux: net/core/hotdata.c
	.netdev_budget = 300,
	/* Must be at least 2 jiffes to guarantee 1 jiffy timeout */
	.netdev_budget_usecs = 2 * USEC_PER_SEC / HZ,

	.tstamp_prequeue = 1,
	.max_backlog = 1000,
	.qdisc_max_burst = 1000,
	.dev_tx_weight = 64,
	.dev_rx_weight = 64,
```

- `netdev_budget` — 300 пакетов на один вызов `net_rx_action()` для всех
  контекстов вместе. `napi_poll()` возвращает, сколько пакетов обработал
  драйвер, и это число вычитается из бюджета.
- `netdev_budget_usecs` — 2 мс при `HZ=1000`. Лимит проверяется по
  `jiffies`, поэтому реальная граница — от одного до двух тиков.
- Если любой из лимитов исчерпан, а работа осталась, счётчик
  `time_squeeze` увеличивается, недоопрошенные контексты возвращаются в
  `poll_list`, и softirq поднимается снова. Повторно он выполнится либо
  при следующем выходе из прерывания, либо в потоке `ksoftirqd`, если
  softirq крутится слишком долго (механика `handle_softirqs()` разобрана
  в главе 18). Растущий `time_squeeze` — признак того, что процессор не
  справляется с приёмом.
- Все три значения — sysctl: `net.core.netdev_budget`,
  `net.core.netdev_budget_usecs`, `net.core.netdev_max_backlog`.

`napi_poll()` вызывает `__napi_poll()`, которая и обращается к драйверу:

```c
// linux: net/core/dev.c
static int __napi_poll(struct napi_struct *n, bool *repoll)
{
	int work, weight;

	weight = n->weight;
...
	work = 0;
	if (napi_is_scheduled(n)) {
		work = n->poll(n, weight);
		trace_napi_poll(n, work, weight);

		xdp_do_check_flushed(n);
	}
...
	if (likely(work < weight))
		return work;
```

Договор между стеком и драйвером выражен в одном сравнении. Драйвер
получает `weight` и обрабатывает не больше. Если он обработал меньше
`weight`, значит, кольцо опустело, драйвер сам завершил опрос
(`napi_complete_done()`) и включил прерывания, а стек считает контекст
свободным. Если обработал ровно `weight`, пакеты, возможно, ещё есть:
контекст остаётся в состоянии `SCHED`, и `napi_poll()` ставит его в
список `repoll`, в конец очереди, чтобы другие контексты тоже получили
своё. Точка трассировки `napi:napi_poll` с параметрами `work` и `weight`
позволяет увидеть этот договор в работе.

### Опрос драйвера

Метод `poll` драйвера e1000:

```c
// linux: drivers/net/ethernet/intel/e1000/e1000_main.c
static int e1000_clean(struct napi_struct *napi, int budget)
{
	struct e1000_adapter *adapter = container_of(napi, struct e1000_adapter,
						     napi);
	int tx_clean_complete = 0, work_done = 0;

	tx_clean_complete = e1000_clean_tx_irq(adapter, &adapter->tx_ring[0]);

	adapter->clean_rx(adapter, &adapter->rx_ring[0], &work_done, budget);

	if (!tx_clean_complete || work_done == budget)
		return budget;

	/* Exit the polling mode, but don't re-enable interrupts if stack might
	 * poll us due to busy-polling
	 */
	if (likely(napi_complete_done(napi, work_done))) {
		if (likely(adapter->itr_setting & 3))
			e1000_set_itr(adapter);
		if (!test_bit(__E1000_DOWN, &adapter->flags))
			e1000_irq_enable(adapter);
	}

	return work_done;
}
```

- Сначала драйвер освобождает отправленные кадры кольца передачи
  (`e1000_clean_tx_irq()`): завершение передачи тоже обрабатывается в
  NAPI, а не в отдельном обработчике.
- Затем `clean_rx` обрабатывает до `budget` принятых кадров.
- Если работа осталась, драйвер возвращает весь бюджет и прерывания не
  включает. Иначе `napi_complete_done()` снимает `NAPI_STATE_SCHED`, и
  только после этого `e1000_irq_enable()` снова разрешает прерывания.
  Порядок важен: если бы прерывания включились раньше, прерывание могло
  бы прийти, пока бит ещё стоит, и `napi_schedule_prep()` в обработчике
  вернул бы ложь — пакет остался бы в кольце без опроса.

Внутри `e1000_clean_rx_irq()` — цикл по дескрипторам:

```c
// linux: drivers/net/ethernet/intel/e1000/e1000_main.c
	while (rx_desc->status & E1000_RXD_STAT_DD) {
		struct sk_buff *skb;
		u8 *data;
		u8 status;

		if (*work_done >= work_to_do)
			break;
		(*work_done)++;
		dma_rmb(); /* read descriptor and rx_buffer_info after status DD */

		status = rx_desc->status;
		length = le16_to_cpu(rx_desc->length);

		data = buffer_info->rxbuf.data;
		prefetch(data);
		skb = e1000_copybreak(adapter, buffer_info, length, data);
		if (!skb) {
			unsigned int frag_len = e1000_frag_len(adapter);

			skb = napi_build_skb(data - E1000_HEADROOM, frag_len);
```

- Цикл идёт, пока у очередного дескриптора стоит бит DD и не исчерпан
  бюджет.
- `dma_rmb()` — барьер чтения для памяти, которую пишет устройство:
  поля дескриптора (длина, ошибки) нужно читать после того, как увидели
  бит DD, а процессор мог бы прочитать их раньше (о барьерах — в
  главе 12).
- Дальше две стратегии. Маленький кадр (меньше порога copybreak)
  копируется в новый маленький skb, а большой буфер остаётся в кольце для
  следующего кадра: копирование сотни байтов дешевле, чем выделение и
  отображение нового буфера. Большой кадр не копируется: `napi_build_skb()`
  строит описатель `sk_buff` вокруг уже заполненного картой буфера, и
  этот буфер уходит в стек, а в кольцо драйвер потом положит новый.

После проверки ошибок и контрольной суммы кадр уходит в стек:

```c
// linux: drivers/net/ethernet/intel/e1000/e1000_main.c
static void e1000_receive_skb(struct e1000_adapter *adapter, u8 status,
			      __le16 vlan, struct sk_buff *skb)
{
	skb->protocol = eth_type_trans(skb, adapter->netdev);

	if (status & E1000_RXD_STAT_VP) {
		u16 vid = le16_to_cpu(vlan) & E1000_RXD_SPC_VLAN_MASK;

		__vlan_hwaccel_put_tag(skb, htons(ETH_P_8021Q), vid);
	}
	napi_gro_receive(&adapter->napi, skb);
}
```

`eth_type_trans()` мы уже видели у loopback. Если карта сама сняла тег
VLAN, драйвер переносит его в метаданные skb. И вместо прямой передачи в
стек пакет отдаётся GRO.

### page_pool и XDP: до появления skb

Драйвер e1000 написан двадцать лет назад, и в одном отношении он уже не
типичен: буферы приёма он берёт у обычного аллокатора и для каждого
нового буфера заново делает отображение DMA. На скорости в миллионы
пакетов в секунду это дорого: выделение страницы, `dma_map_page()`, а
после того как стек освободит skb, — снятие отображения и возврат
страницы аллокатору. Современные драйверы берут буферы из page_pool
(`net/core/page_pool.c`) — пула страниц, привязанного к одной очереди
приёма.

Устройство page_pool следует из того, как используется буфер приёма.
Драйвер создаёт пул вызовом `page_pool_create()` при открытии очереди и
просит у него страницы (`page_pool_alloc_pages()`,
`page_pool_alloc_frag()` для половинок страниц). Пул отображает страницу
для DMA один раз, при первой выдаче, и хранит адрес DMA рядом с ней.
Драйвер строит skb вокруг такой страницы и помечает его
`skb_mark_for_recycle()` (флаг `skb->pp_recycle`). Когда стек освободит
skb, код освобождения увидит этот флаг и вернёт страницу не в buddy
allocator (см. главу 10), а в её пул — вместе с готовым отображением DMA.
Если освобождение происходит в том же NAPI-контексте, страница кладётся
в маленький кэш пула без блокировок; иначе — в кольцо `ptr_ring`,
откуда драйвер заберёт её при следующем пополнении кольца приёма. В
установившемся режиме одни и те же страницы ходят по кругу «кольцо
приёма → стек → пул → кольцо приёма», и ни аллокатор, ни IOMMU на этом
круге не участвуют.

page_pool нужен и для XDP (eXpress Data Path). XDP — это программа BPF,
которую можно прикрепить к сетевому интерфейсу (`ip link set dev eth0
xdp obj prog.o`) и которую драйвер вызывает в своём NAPI poll для
каждого принятого кадра — ещё до того, как выделен `sk_buff`. Программа
получает `struct xdp_buff`: указатели `data` и `data_end` на кадр в
буфере приёма и `data_hard_start` на начало буфера, перед которым
драйвер оставил `XDP_PACKET_HEADROOM` (256 байтов) свободного места, чтобы
программа могла дописать заголовок. Программа читает и меняет байты
кадра и возвращает одно из значений:

```c
// linux: include/uapi/linux/bpf.h
/* User return codes for XDP prog type.
 * A valid XDP program must return one of these defined values. All other
 * return codes are reserved for future use. Unknown return codes will
 * result in packet drops and a warning via bpf_warn_invalid_xdp_action().
 */
enum xdp_action {
	XDP_ABORTED = 0,
	XDP_DROP,
	XDP_PASS,
	XDP_TX,
	XDP_REDIRECT,
};
```

- `XDP_DROP` — отбросить кадр. Драйверу достаточно вернуть буфер в
  кольцо приёма: ни skb, ни освобождения памяти, ни прохода по стеку.
  Так строят защиту от DDoS: отбрасывание стоит десятки наносекунд на
  кадр.
- `XDP_PASS` — пропустить в обычный стек: драйвер строит skb вокруг
  буфера (возможно, изменённого программой) и отдаёт его в GRO, как
  в e1000.
- `XDP_TX` — отправить кадр обратно через ту же карту, обычно после того
  как программа поменяла местами адреса. Так работают балансировщики
  нагрузки, которые отвечают, не поднимая пакет в стек.
- `XDP_REDIRECT` — передать кадр другому устройству, на другой
  процессор (через map типа `cpumap`) или в сокет `AF_XDP`, через который
  программа user space получает кадры прямо из памяти, общей с драйвером.
- `XDP_ABORTED` — ошибка в программе; кадр отбрасывается с событием
  трассировки `xdp:xdp_exception`.

Если драйвер не поддерживает XDP, программу можно прикрепить в режиме
generic (`xdpgeneric`): тогда её вызывает `do_xdp_generic()` в начале
`__netif_receive_skb_core()`, уже после выделения skb. Семантика та же,
но выигрыша в скорости почти нет: этот режим нужен для отладки программ
и для драйверов без поддержки XDP. Мы встретим эту ветку при разборе
`__netif_receive_skb_core()`.

XDP и page_pool связаны напрямую. Кадр, который программа вернула через
`XDP_TX` или `XDP_REDIRECT`, уходит из драйвера без skb, и когда передача
закончится, его страницу нужно вернуть в тот пул, из которого она
пришла. Поэтому драйвер с XDP регистрирует свой пул как модель памяти
очереди приёма (`xdp_rxq_info_reg_mem_model()` с типом
`MEM_TYPE_PAGE_POOL`), и путь завершения передачи по этой информации
возвращает страницу на место.

### GRO

GRO (Generic Receive Offload) — склейка на приёме. Поток TCP-сегментов
одного соединения, пришедших в одном опросе, объединяется в один большой
skb, прежде чем пойти вверх по стеку. Дальше IP, netfilter и TCP
обрабатывают один пакет на 64 КиБ вместо сорока пяти по 1448 байтов, и
стоимость обработки заголовков делится на все склеенные сегменты.

Механика такая. `gro_receive_skb()` вычисляет корзину по хешу пакета и
сравнивает его с пакетами, уже ждущими в этой корзине (не больше
`MAX_GRO_SKBS` = 8 на корзину). Каждый уровень проверяет свой заголовок
через цепочку обработчиков: `inet_gro_receive()` — совпадают ли адреса и
можно ли склеить IP-заголовки, `tcp4_gro_receive()` — тот же ли это
поток, идёт ли номер последовательности сразу за данными накопленного
пакета, совпадают ли номер подтверждения, опции и флаги и не длиннее ли
сегмент MSS. Если подходит, данные нового сегмента добавляются к
накопленному skb как фрагменты, и новый описатель освобождается. Если
нет — пакет начинает свою цепочку. Сегмент короче MSS или с флагом
`PSH`, `URG`, `RST`, `SYN`, `FIN` присоединяется последним: после него
накопленный пакет сразу уходит в стек, потому что отправитель этими
признаками сообщает о конце порции данных или о смене состояния. Кроме
того, накопленные пакеты уходят в стек, когда драйвер завершает опрос
(`napi_complete_done()` сбрасывает GRO), а при непрерывном потоке, когда
драйвер каждый раз расходует весь бюджет, `__napi_poll()` выталкивает
пакеты, ждущие дольше одного тика.

После GRO пакеты не передаются в стек по одному, а собираются в список
`gro_normal` (по 8 штук, `gro_normal_batch`) и уходят пачкой через
`netif_receive_skb_list_internal()`. Пачечная обработка экономит на
промахах кэша инструкций: обработчик каждого уровня вызывается один раз
для списка пакетов, а не по разу на пакет.

На loopback GRO не нужен: пакеты и так размером до 64 КиБ. Для настоящих
карт есть и аппаратный вариант — LRO и аппаратный GRO, когда склеивает
сама карта.

### Backlog процессора и RPS

Если у карты одна очередь приёма, вся обработка идёт на одном
процессоре. RPS (Receive Packet Steering) — программная замена RSS: на
процессоре, принявшем пакет, вычисляется хеш потока, по нему выбирается
процессор из маски `/sys/class/net/<устройство>/queues/rx-N/rps_cpus`, и
пакет ставится в очередь этого процессора, а дальнейшая обработка
(IP, TCP) идёт там. RFS (Receive Flow Steering) идёт дальше и выбирает
процессор, на котором последний раз работал читающий сокет процесс.

```c
// linux: net/core/dev.c
static int netif_receive_skb_internal(struct sk_buff *skb)
{
	int ret;
...
	rcu_read_lock();
#ifdef CONFIG_RPS
	if (static_branch_unlikely(&rps_needed)) {
		struct rps_dev_flow voidflow, *rflow = &voidflow;
		int cpu = get_rps_cpu(skb->dev, skb, &rflow);

		if (cpu >= 0) {
			ret = enqueue_to_backlog(skb, cpu, &rflow->last_qtail);
			rcu_read_unlock();
			return ret;
		}
	}
#endif
	ret = __netif_receive_skb(skb);
	rcu_read_unlock();
	return ret;
}
```

`rps_needed` — static key: условный переход, который ядро переписывает
прямо в машинном коде при включении функции. Пока RPS нигде не настроен,
проверка стоит ноль и пакет идёт прямо в `__netif_receive_skb()`. С RPS он
попадает в `enqueue_to_backlog()` — ту же функцию, через которую
`__netif_rx()` принимает пакеты loopback и других программных устройств.

```c
// linux: net/core/dev.c
	sd = &per_cpu(softnet_data, cpu);

	qlen = skb_queue_len_lockless(&sd->input_pkt_queue);
	max_backlog = READ_ONCE(net_hotdata.max_backlog);
	if (unlikely(qlen > max_backlog) ||
	    skb_flow_limit(skb, qlen, max_backlog))
		goto cpu_backlog_drop;
	backlog_lock_irq_save(sd, &flags);
	qlen = skb_queue_len(&sd->input_pkt_queue);
	if (likely(qlen <= max_backlog)) {
...
		if (!qlen) {
			/* Schedule NAPI for backlog device. We can use
			 * non atomic operation as we own the queue lock.
			 */
			if (!__test_and_set_bit(NAPI_STATE_SCHED,
						&sd->backlog.state))
				napi_schedule_rps(sd);
		}
		__skb_queue_tail(&sd->input_pkt_queue, skb);
```

- Очередь `input_pkt_queue` — per-CPU, длиной до `netdev_max_backlog`
  (1000) пакетов. Сверх этого пакеты отбрасываются, и счётчик потерь
  процессора растёт — это вторая колонка `/proc/net/softnet_stat`.
- Первый пакет в пустой очереди планирует NAPI-контекст `sd->backlog`.
  Это обычный `napi_struct`, только без драйвера: его метод `poll` —
  `process_backlog()`, который достаёт пакеты из очереди и отдаёт их
  `__netif_receive_skb()`. Так программные устройства и RPS вписаны в ту
  же модель NAPI с бюджетом.
- `napi_schedule_rps()` для чужого процессора не поднимает softirq
  напрямую, а ставит его `softnet_data` в список, по которому в конце
  `net_rx_action()` рассылаются IPI (межпроцессорные прерывания, см.
  главу 18): пусть целевой процессор сам запустит у себя `NET_RX`.

Для loopback это означает: пакет, отправленный программой, ставится в
`input_pkt_queue` процессора отправителя, и softirq `NET_RX` выполняется
там же, когда отправитель выходит из участка с запрещёнными softirq. Мы
наблюдали это в главе 18: 10 000 датаграмм через loopback дали 10 000
запусков `NET_RX` на процессоре отправителя.

### `__netif_receive_skb_core()`: снифферы и протоколы

Центральная функция приёма раздаёт пакет всем, кто на него подписан. Её
работа делится на этапы, и порядок этапов объясняет многое в поведении
сетевых инструментов.

```c
// linux: net/core/dev.c
	list_for_each_entry_rcu(ptype, &dev_net_rcu(skb->dev)->ptype_all,
				list) {
		if (unlikely(pt_prev))
			ret = deliver_skb(skb, pt_prev, orig_dev);
		pt_prev = ptype;
	}

	list_for_each_entry_rcu(ptype, &skb->dev->ptype_all, list) {
		if (unlikely(pt_prev))
			ret = deliver_skb(skb, pt_prev, orig_dev);
		pt_prev = ptype;
	}

skip_taps:
#ifdef CONFIG_NET_INGRESS
```

1. **XDP в generic-режиме** (`do_xdp_generic()`), если программа XDP
   прикреплена к устройству без поддержки драйвера. Настоящий XDP работает
   ещё раньше — в драйвере, до выделения skb.
2. **Taps — список `ptype_all`.** Это обработчики «всех пакетов любого
   протокола», в первую очередь сокеты `AF_PACKET`, через которые работают
   `tcpdump` и `wireshark`. Здесь работает приём с `pt_prev`: функция
   доставляет пакет предыдущему подписчику, когда находит следующего, чтобы
   последнему отдать пакет без лишнего увеличения счётчика ссылок.
   `deliver_skb()` увеличивает `skb->users`, и снифферы получают тот же
   skb, а не копию.
3. **Ingress: tc и netfilter.** `sch_handle_ingress()` выполняет фильтры
   `tc` на входе (в том числе программы BPF), `nf_ingress()` — hook
   netfilter `NF_NETDEV_INGRESS` для таблиц семейства `netdev`.
4. **VLAN и `rx_handler`.** Пакет с тегом VLAN передаётся VLAN-устройству;
   если у устройства есть `rx_handler` (мост, bonding), пакет уходит ему,
   и тот может вернуть `RX_HANDLER_ANOTHER` — «обработай ещё раз, теперь
   от имени другого устройства», это переход на метку `another_round`.
5. **Обработчик протокола — `ptype_base`.** Хеш-таблица обработчиков по
   EtherType.

Отсюда известный факт: `tcpdump` видит входящие пакеты до netfilter, а
значит, видит и те, что межсетевой экран потом отбросит. А пакет,
отброшенный XDP или фильтром `tc` раньше, `tcpdump` на приёме не увидит.

Последний этап:

```c
// linux: net/core/dev.c
	type = skb->protocol;

	/* deliver only exact match when indicated */
	if (likely(!deliver_exact)) {
		deliver_ptype_list_skb(skb, &pt_prev, orig_dev, type,
				       &ptype_base[ntohs(type) &
						   PTYPE_HASH_MASK]);
```

Для IPv4 в `ptype_base` зарегистрирована `struct packet_type`:

```c
// linux: net/ipv4/af_inet.c
static struct packet_type ip_packet_type __read_mostly = {
	.type = cpu_to_be16(ETH_P_IP),
	.func = ip_rcv,
	.list_func = ip_list_rcv,
};
```

Пакет с EtherType `0x0800` попадает в `ip_rcv()`, а пачка из GRO — в
`ip_list_rcv()`, пачечный вариант с той же логикой.

### IP: проверка, маршрут, доставка

```c
// linux: net/ipv4/ip_input.c
int ip_rcv(struct sk_buff *skb, struct net_device *dev, struct packet_type *pt,
	   struct net_device *orig_dev)
{
	struct net *net = dev_net(dev);

	skb = ip_rcv_core(skb, net);
	if (skb == NULL)
		return NET_RX_DROP;

	return NF_HOOK(NFPROTO_IPV4, NF_INET_PRE_ROUTING,
		       net, NULL, skb, dev, NULL,
		       ip_rcv_finish);
}
```

`ip_rcv_core()` выполняет проверки заголовка: пакет не чужой (кадры,
пойманные в promiscuous-режиме для снифферов, здесь отбрасываются),
версия 4, длина заголовка не меньше 20 байтов, контрольная сумма
заголовка верна, общая длина не больше длины skb (лишние байты кадра —
заполнение Ethernet до минимального размера — обрезаются). Затем
`NF_HOOK` — первая точка netfilter, `PRE_ROUTING`. Конструкцию `NF_HOOK`
мы разберём в разделе про netfilter; пока достаточно знать, что она
вызывает зарегистрированные функции и, если все сказали «пропустить»,
вызывает функцию продолжения `ip_rcv_finish()`.

`ip_rcv_finish()` должна решить главный вопрос IP: что делать с пакетом.
Ответ — маршрутизация. Для этого есть два пути. Быстрый — early demux:
если пакет TCP или UDP, `tcp_v4_early_demux()` сразу ищет установленный
сокет в `ehash`, и если сокет найден и у него закэширован маршрут
входящих пакетов (`sk_rx_dst`), этот маршрут прикрепляется к skb без
поиска в таблице. Медленный — `ip_route_input_noref()`: поиск в FIB
(Forwarding Information Base), таблице маршрутов, устроенной как
сжатое префиксное дерево (LC-trie, `net/ipv4/fib_trie.c`). Таблиц
несколько, порядок их просмотра задают правила маршрутизации (policy
routing):

```text
$ ip rule show
0:	from all lookup local
32766:	from all lookup main
32767:	from all lookup default
$ ip route show table local dev lo
local 127.0.0.0/8 proto kernel scope host src 127.0.0.1
local 127.0.0.1 proto kernel scope host src 127.0.0.1
broadcast 127.255.255.255 proto kernel scope link src 127.0.0.1
```

Первой просматривается таблица `local`, которую ядро заполняет само при
назначении адресов интерфейсам: в ней все адреса этой машины с типом
`local` и широковещательные адреса. Поэтому ответ на вопрос «этот пакет
мне?» — это тоже поиск маршрута: если нашёлся маршрут типа `local`, пакет
адресован этой машине. Обычные маршруты (`ip route`) — в таблице `main`.

Результат поиска — `struct dst_entry` (для IPv4 — внутри `struct
rtable`), который прикрепляется к skb. Его главные поля — указатели на
функции `input` и `output`: для локального пакета `input` =
`ip_local_deliver`, для транзитного — `ip_forward`, для ошибки —
функция, отвечающая ICMP «host unreachable». Дальше `ip_rcv_finish()`
просто вызывает `dst_input(skb)`, то есть `skb_dst(skb)->input(skb)`.
Таким образом, решение о судьбе пакета принимается один раз, при поиске
маршрута, а дальше выражено указателем на функцию.

```c
// linux: net/ipv4/ip_input.c
int ip_local_deliver(struct sk_buff *skb)
{
	/*
	 *	Reassemble IP fragments.
	 */
	struct net *net = dev_net(skb->dev);

	if (ip_is_fragment(ip_hdr(skb))) {
		if (ip_defrag(net, skb, IP_DEFRAG_LOCAL_DELIVER))
			return 0;
	}

	return NF_HOOK(NFPROTO_IPV4, NF_INET_LOCAL_IN,
		       net, NULL, skb, skb->dev, NULL,
		       ip_local_deliver_finish);
}
```

Локальная доставка начинается со сборки фрагментов: если IP-пакет был
разрезан по дороге, части копятся в очереди сборки, и `ip_defrag()`
возвращает ненулевое значение, пока пакет не собран целиком. Собранный
пакет проходит вторую точку netfilter, `LOCAL_IN` (в nftables — цепочка с
hook `input`), и попадает в `ip_local_deliver_finish()`. Та снимает
IP-заголовок (`__skb_pull()` на длину заголовка) и вызывает обработчик
протокола из таблицы `inet_protos[]`, индексированной номером протокола:

```c
// linux: net/ipv4/ip_input.c
void ip_protocol_deliver_rcu(struct net *net, struct sk_buff *skb, int protocol)
{
	const struct net_protocol *ipprot;
	int raw, ret;

resubmit:
	raw = raw_local_deliver(skb, protocol);

	ipprot = rcu_dereference(inet_protos[protocol]);
	if (ipprot) {
...
		ret = INDIRECT_CALL_2(ipprot->handler, tcp_v4_rcv, udp_rcv,
				      skb);
		if (ret < 0) {
			protocol = -ret;
			goto resubmit;
		}
		__IP_INC_STATS(net, IPSTATS_MIB_INDELIVERS);
	} else {
		if (!raw) {
			if (xfrm4_policy_check(NULL, XFRM_POLICY_IN, skb)) {
				__IP_INC_STATS(net, IPSTATS_MIB_INUNKNOWNPROTOS);
				icmp_send(skb, ICMP_DEST_UNREACH,
					  ICMP_PROT_UNREACH, 0);
			}
```

- `raw_local_deliver()` сначала отдаёт копию пакета всем сырым сокетам,
  подписанным на этот протокол.
- Затем — обработчик протокола: для 6 — `tcp_v4_rcv()`, для 17 —
  `udp_rcv()`. Отрицательный результат означает «это инкапсуляция,
  обработай внутренний пакет протоколом с таким номером» — так работают
  некоторые туннели.
- Если протокол неизвестен и сырых сокетов нет, отправителю уходит ICMP
  «protocol unreachable».

### TCP: поиск сокета, backlog, пробуждение

`tcp_v4_rcv()` проверяет заголовок и контрольную сумму, а затем ищет
сокет функцией `__inet_lookup_skb()`, разобранной выше (сначала `ehash`,
потом слушающие сокеты). Дальше — ветвление по состоянию найденного
сокета: облегчённый объект TIME_WAIT, запрос на соединение
(`TCP_NEW_SYN_RECV`), слушающий сокет, полноценное соединение. Вот
обработка обычного соединения:

```c
// linux: net/ipv4/tcp_ipv4.c
	if (sk->sk_state == TCP_LISTEN) {
		ret = tcp_v4_do_rcv(sk, skb);
		goto put_and_return;
	}

	sk_incoming_cpu_update(sk);

	bh_lock_sock_nested(sk);
	tcp_segs_in(tcp_sk(sk), skb);
	ret = 0;
	if (!sock_owned_by_user(sk)) {
		ret = tcp_v4_do_rcv(sk, skb);
	} else {
		if (tcp_add_backlog(sk, skb, &drop_reason))
			goto discard_and_relse;
	}
	bh_unlock_sock(sk);
```

Это ключевое место для понимания конкурентного доступа к сокету.

- `bh_lock_sock_nested()` берёт spinlock сокета `sk_lock.slock`. Softirq
  не может спать, поэтому берёт только его.
- `sock_owned_by_user()` проверяет, не владеет ли сокетом процесс:
  `lock_sock()` в `recv()`, `send()`, `setsockopt()` берёт тот же
  spinlock, ставит флаг владельца `owned` и отпускает spinlock, после чего
  процесс работает с сокетом, возможно, засыпая.
- Если сокет свободен, сегмент обрабатывается сразу: `tcp_v4_do_rcv()` →
  `tcp_rcv_established()` — обработка подтверждений, данных, окон.
- Если сокет занят процессом, сегмент откладывается в `sk_backlog`
  (`tcp_add_backlog()`; если backlog переполнен — предел равен двум
  `sk_rcvbuf`, половине `sk_sndbuf` и ещё 64 КиБ запаса — сегмент
  отбрасывается). Обработает его сам
  процесс, когда отпустит сокет:

```c
// linux: net/core/sock.c
void __release_sock(struct sock *sk)
	__releases(&sk->sk_lock.slock)
	__acquires(&sk->sk_lock.slock)
{
	struct sk_buff *skb, *next;
	int nb = 0;

	while ((skb = sk->sk_backlog.head) != NULL) {
		sk->sk_backlog.head = sk->sk_backlog.tail = NULL;

		spin_unlock_bh(&sk->sk_lock.slock);

		do {
			next = skb->next;
			prefetch(next);
			DEBUG_NET_WARN_ON_ONCE(skb_dst_is_noref(skb));
			skb_mark_not_on_list(skb);
			sk_backlog_rcv(sk, skb);

			skb = next;

			if (!(++nb & 15))
				cond_resched();
		} while (skb);

		spin_lock_bh(&sk->sk_lock.slock);
	}
```

`release_sock()` вызывает `__release_sock()`, а та забирает весь список
backlog, отпускает spinlock (чтобы softirq могли добавлять новые
сегменты) и прогоняет каждый через `sk_backlog_rcv`, то есть
`tcp_v4_do_rcv()`, — ту же функцию, что вызвал бы softirq. Через каждые
16 сегментов процесс проверяет, не пора ли уступить процессор. Цикл
повторяется, пока backlog не опустеет. В итоге обработка любого сегмента
сериализована с работой процесса над сокетом без того, чтобы softirq
когда-либо ждал.

Когда TCP принял данные в правильном порядке, `tcp_queue_rcv()` кладёт
skb в `sk_receive_queue` (или приклеивает данные к последнему skb
очереди, если они помещаются), и `tcp_data_ready()` вызывает
`sk->sk_data_ready`:

```c
// linux: net/core/sock.c
void sock_def_readable(struct sock *sk)
{
	struct socket_wq *wq;

	trace_sk_data_ready(sk);

	rcu_read_lock();
	wq = rcu_dereference(sk->sk_wq);
	if (skwq_has_sleeper(wq))
		wake_up_interruptible_sync_poll(&wq->wait, EPOLLIN | EPOLLPRI |
						EPOLLRDNORM | EPOLLRDBAND);
	sk_wake_async_rcu(sk, SOCK_WAKE_WAITD, POLL_IN);
	rcu_read_unlock();
}
```

Это обычное пробуждение по очереди ожидания (см. главу 16): в очереди
сокета могут спать задача в `recv()`, задача в `poll()` и запись `epoll`,
и ключ `EPOLLIN` позволяет разбудить только тех, кого интересует
готовность на чтение. Суффикс `_sync` подсказывает планировщику, что
будящий скоро освободит процессор, и разбуженную задачу не стоит сразу
переносить на другой процессор. `sk_wake_async_rcu()` посылает `SIGIO`
владельцу сокета, если тот включил асинхронное уведомление.

Проснувшаяся задача в `tcp_recvmsg()` копирует данные из skb очереди в
буфер пользователя, освобождает пустые skb (уменьшая `sk_rmem_alloc`) и,
если окно приёма заметно выросло, отправляет подтверждение с новым окном.
Путь пакета на приём закончен.

Bypass этого пути — busy polling: если у сокета задан `SO_BUSY_POLL`
(или sysctl `net.core.busy_read`), задача в `recv()` при пустой очереди
не засыпает, а сама вызывает `poll` NAPI-контекста, через который пришёл
последний пакет сокета (`sk_napi_id`). Это убирает задержку пробуждения
ценой занятого процессора.

### Наблюдение: `/proc/net/softnet_stat`

Статистику приёма по процессорам ядро выводит в `/proc/net/softnet_stat`,
по строке на процессор, шестнадцатеричными числами:

```c
// linux: net/core/net-procfs.c
	seq_printf(seq,
		   "%08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x %08x "
		   "%08x %08x\n",
		   READ_ONCE(sd->processed),
		   numa_drop_read(&sd->drop_counters),
		   READ_ONCE(sd->time_squeeze), 0,
		   0, 0, 0, 0, /* was fastroute */
		   0,	/* was cpu_collision */
		   READ_ONCE(sd->received_rps), flow_limit_count,
		   input_qlen + process_qlen, (int)seq->index,
		   input_qlen, process_qlen);
```

Колонки: 1 — обработано пакетов, 2 — отброшено из-за переполнения
`input_pkt_queue`, 3 — `time_squeeze`, 10 — получено через RPS от других
процессоров, 11 — срабатывания flow limit, 12 — текущая длина backlog,
13 — номер процессора. Колонки 4–9 исторические и всегда нули. Расшифруем
их на нашей машине:

```text
$ while read p d s x4 x5 x6 x7 x8 x9 r f q c rest; do
>   echo "cpu$((0x$c)) processed=$((0x$p)) dropped=$((0x$d)) squeezed=$((0x$s))"
> done < /proc/net/softnet_stat
cpu0 processed=7063218 dropped=0 squeezed=303
cpu1 processed=380117 dropped=0 squeezed=127
cpu2 processed=321742 dropped=0 squeezed=193
cpu3 processed=607216 dropped=0 squeezed=218
cpu4 processed=67979 dropped=0 squeezed=108
cpu5 processed=96415 dropped=0 squeezed=127
```

Потерь из-за backlog нет. Ненулевой `squeezed` показывает, что
`net_rx_action()` иногда выходил по бюджету или времени, не опустошив
очереди: при всплесках трафика это нормально, при постоянном росте —
повод увеличить `netdev_budget` или распределить приём по процессорам.

## Путь пакета на передачу

### От `send()` до TCP

`send()` на TCP-сокете приходит в `tcp_sendmsg()`, которая берёт
`lock_sock()` и вызывает `tcp_sendmsg_locked()`. Задача этой функции —
скопировать данные пользователя в skb очереди отправки
`sk_write_queue`. Она не делит данные на сегменты размером MSS: skb в
очереди отправки обычно крупнее, до `size_goal` — размера, который
может уйти одним «суперпакетом» при GSO и TSO (о них ниже), обычно
около 64 КиБ. Резать на сегменты будут позже, как можно ниже по стеку.

```c
// linux: net/ipv4/tcp.c
new_segment:
			if (!sk_stream_memory_free(sk))
				goto wait_for_space;
...
			first_skb = tcp_rtx_and_write_queues_empty(sk);
			skb = tcp_stream_alloc_skb(sk, sk->sk_allocation,
						   first_skb);
			if (!skb)
				goto wait_for_space;
...
			tcp_skb_entail(sk, skb);
			copy = size_goal;
...
			copy = tcp_wmem_schedule(sk, copy);
			if (!copy)
				goto wait_for_space;

			err = skb_copy_to_page_nocache(sk, &msg->msg_iter, skb,
						       pfrag->page,
						       pfrag->offset,
						       copy);
```

- Если последний skb очереди заполнен, нужен новый. Прежде чем выделять,
  `sk_stream_memory_free()` проверяет, что `sk_wmem_queued` не достиг
  `sk_sndbuf`. Если достиг, задача уходит в `wait_for_space` и засыпает
  в `sk_stream_wait_memory()` — это и есть блокирующий `send()`. Для
  неблокирующего сокета там же возвращается `EAGAIN`.
- `tcp_stream_alloc_skb()` выделяет skb с маленькой линейной частью —
  только под заголовки, — и `tcp_skb_entail()` ставит его в хвост
  `sk_write_queue`.
- Данные копируются не в линейную часть, а в страницы: `sk_page_frag()`
  — это страница-«блокнот» сокета (или задачи), куда последовательно
  дописываются данные, а skb получает на неё фрагмент. Так skb легко
  растёт до десятков килобайтов без больших непрерывных выделений.
- `tcp_wmem_schedule()` резервирует память в учёте протокола TCP, общем
  для всех сокетов (sysctl `tcp_mem`). При глобальной нехватке памяти
  под буферы TCP запись тоже ждёт.

Скопировав данные, функция вызывает `tcp_push()`, а та —
`tcp_write_xmit()`, которая решает, что из очереди можно отправить
прямо сейчас. Её главный цикл мы разберём в разделе про окна TCP; здесь
важно, что для каждого отправляемого skb она вызывает
`tcp_transmit_skb()`. Та делает клон skb — оригинал остаётся в очереди
повторной передачи `tcp_rtx_queue` до подтверждения, — пишет в headroom
клона заголовок TCP через `skb_push()`, вычисляет номер окна для
объявления и опции и передаёт клон в IP через
`icsk->icsk_af_ops->queue_xmit`, то есть `ip_queue_xmit()`.

### IP: маршрут и `ip_output()`

`ip_queue_xmit()` берёт маршрут из кэша сокета `sk_dst_cache`: у
подключённого сокета маршрут к собеседнику найден один раз при
`connect()` и проверяется только на устаревание. Затем функция пишет
IP-заголовок (`skb_push()` на 20 байтов плюс опции): адреса, TTL, номер
протокола, идентификатор. Дальше — две точки netfilter:

```c
// linux: net/ipv4/ip_output.c
int __ip_local_out(struct net *net, struct sock *sk, struct sk_buff *skb)
{
	struct iphdr *iph = ip_hdr(skb);

	IP_INC_STATS(net, IPSTATS_MIB_OUTREQUESTS);

	iph_set_totlen(iph, skb->len);
	ip_send_check(iph);
...
	skb->protocol = htons(ETH_P_IP);

	return nf_hook(NFPROTO_IPV4, NF_INET_LOCAL_OUT,
		       net, sk, skb, NULL, skb_dst_dev(skb),
		       dst_output);
}
```

`ip_send_check()` вычисляет контрольную сумму IP-заголовка — после того,
как записана окончательная длина. Hook `LOCAL_OUT` видят только пакеты,
порождённые на этой машине. После него `dst_output()` вызывает
`skb_dst(skb)->output`, для обычного маршрута — `ip_output()`:

```c
// linux: net/ipv4/ip_output.c
int ip_output(struct net *net, struct sock *sk, struct sk_buff *skb)
{
	struct net_device *dev, *indev = skb->dev;
	int ret_val;

	rcu_read_lock();
	dev = skb_dst_dev_rcu(skb);
	skb->dev = dev;
	skb->protocol = htons(ETH_P_IP);

	ret_val = NF_HOOK_COND(NFPROTO_IPV4, NF_INET_POST_ROUTING,
				net, sk, skb, indev, dev,
				ip_finish_output,
				!(IPCB(skb)->flags & IPSKB_REROUTED));
```

Здесь skb впервые получает устройство, через которое уйдёт, и проходит
hook `POST_ROUTING`. Его видят все исходящие пакеты, и локальные, и
транзитные: поэтому именно здесь выполняется source NAT (подмена адреса
отправителя), который должен знать окончательный выходной интерфейс.
`ip_finish_output()` проверяет, не больше ли пакет MTU: большой пакет
без GSO нарезается на IP-фрагменты, а GSO-пакет пропускается целиком —
его нарежут на сегменты позже.

### Соседи: от IP-адреса к MAC-адресу

Маршрут говорит, через какое устройство и какому следующему узлу
(соседу) отправить пакет: самому получателю, если тот в той же сети, или
шлюзу. Но кадру Ethernet нужен MAC-адрес соседа. Это задача подсистемы
neighbour, общей для ARP (IPv4) и NDP (IPv6).

```c
// linux: net/ipv4/ip_output.c
	rcu_read_lock();
	neigh = ip_neigh_for_gw(rt, skb, &is_v6gw);
	if (!IS_ERR(neigh)) {
		int res;

		sock_confirm_neigh(skb, neigh);
		/* if crossing protocols, can not use the cached header */
		res = neigh_output(neigh, skb, is_v6gw);
		rcu_read_unlock();
		return res;
	}
	rcu_read_unlock();
```

`ip_neigh_for_gw()` находит или создаёт запись `struct neighbour` для
адреса следующего узла в таблице соседей устройства. Дальше
`neigh_output()` смотрит на состояние записи.

- **Запись достоверна** (`NUD_REACHABLE`, `NUD_STALE` и т. п.). У записи
  есть закэшированный готовый заголовок канального уровня `hh_cache`, и
  он копируется в headroom пакета одним `memcpy()`, после чего пакет
  уходит в `dev_queue_xmit()`. Это обычный путь.
- **Адрес неизвестен** (`NUD_NONE`, `NUD_INCOMPLETE`). Пакет ставится в
  маленькую очередь записи (`arp_queue`), а ядро рассылает ARP-запрос «у
  кого адрес X?». Когда придёт ответ, запись получит MAC-адрес, перейдёт
  в `NUD_REACHABLE`, и отложенные пакеты уйдут. Если ответа нет после
  нескольких попыток — запись становится `NUD_FAILED`, пакеты
  отбрасываются, а отправитель получает ошибку `EHOSTUNREACH`.

Достоверность записи поддерживается без лишних запросов. Вызов
`sock_confirm_neigh()` выше — это подтверждение от TCP: если на
соединение приходят подтверждения, значит, сосед жив, и переспрашивать
его не нужно. Без таких подтверждений запись со временем стареет до
`NUD_STALE`, и при следующей отправке ядро проверит соседа заново
(`NUD_DELAY`, `NUD_PROBE`). Таблицу видно командой `ip neigh`.

### `dev_queue_xmit()`: очередь устройства

Кадр с заголовками всех уровней попадает в `__dev_queue_xmit()`:

```c
// linux: net/core/dev.c
	/* Disable soft irqs for various locks below. Also
	 * stops preemption for RCU.
	 */
	rcu_read_lock_bh();

	skb_update_prio(skb);
...
	if (!txq)
		txq = netdev_core_pick_tx(dev, skb, sb_dev);

	q = rcu_dereference_bh(txq->qdisc);

	trace_net_dev_queue(skb);
	if (q->enqueue) {
		rc = __dev_xmit_skb(skb, q, dev, txq);
		goto out;
	}

	/* The device has no queue. Common case for software devices:
	 * loopback, all the sorts of tunnels...
```

- `rcu_read_lock_bh()` запрещает softirq на этом процессоре: дальше
  берутся блокировки, которые softirq `NET_TX` тоже берёт, и если бы он
  прервал нас, держащих блокировку, получилась бы взаимоблокировка.
  Поэтому при выходе из этого участка, в `rcu_read_unlock_bh()`,
  выполнятся накопившиеся softirq — в том числе `NET_RX` от loopback.
- Перед выбором очереди (в опущенной части) могут выполниться фильтры
  выхода: hook netfilter `NF_NETDEV_EGRESS` и `tc` egress.
- `netdev_core_pick_tx()` выбирает очередь передачи устройства (по XPS
  или хешу потока).
- Если у очереди есть qdisc с методом `enqueue`, кадр идёт через неё.
  Иначе (qdisc `noqueue`, как у `lo`) драйвер вызывается сразу, в ветке,
  начинающейся с комментария про программные устройства.

### qdisc

Qdisc (queueing discipline) — объект, который решает, в каком порядке и
когда кадры уходят в устройство. Сама очередь драйвера — кольцо
передачи — устроена как FIFO и управлять ею нельзя: что попало в кольцо,
то уйдёт. Qdisc стоит перед кольцом и копит кадры, когда кольцо занято, а
значит, может их переупорядочивать, ограничивать скорость, отбрасывать,
делить полосу между потоками. По умолчанию ядро ставит на каждую очередь
`pfifo_fast` (`default_qdisc_ops`) — три приоритетные полосы FIFO,
полоса выбирается по полю приоритета skb. Дистрибутивы меняют умолчание
через sysctl `net.core.default_qdisc`, и в Ubuntu это `fq_codel`:

```text
$ grep -h default_qdisc /usr/lib/sysctl.d/*.conf
-net.core.default_qdisc = fq_codel
-net.core.default_qdisc = fq_codel
```

`fq_codel` раскладывает кадры по потокам (по хешу адресов и портов),
обслуживает потоки по очереди, и в каждом потоке алгоритм CoDel следит за
временем пребывания кадров в очереди: если оно дольше 5 мс на протяжении
100 мс, кадры начинают отбрасываться (или помечаться ECN). Так одна
загрузка большого файла не создаёт многосекундную очередь, в которой
стоят пакеты интерактивных соединений. Явление, с которым он борется,
называется bufferbloat: избыточные буферы, в которых задержка растёт без
пользы для пропускной способности.

Вход в qdisc — `__dev_xmit_skb()`. В ядре 7.0 он устроен так, чтобы
процессоры, одновременно отправляющие в одну qdisc, не толкались на её
блокировке:

```c
// linux: net/core/dev.c
	first_n = READ_ONCE(q->defer_list.first);
	do {
		if (first_n && !defer_count) {
			defer_count = atomic_long_inc_return(&q->defer_count);
			if (unlikely(defer_count > READ_ONCE(net_hotdata.qdisc_max_burst))) {
				kfree_skb_reason(skb, SKB_DROP_REASON_QDISC_BURST_DROP);
				return NET_XMIT_DROP;
			}
		}
		skb->ll_node.next = first_n;
	} while (!try_cmpxchg(&q->defer_list.first, &first_n, &skb->ll_node));

	/* If defer_list was not empty, we know the cpu which queued
	 * the first skb will process the whole list for us.
	 */
	if (first_n)
		return NET_XMIT_SUCCESS;

	spin_lock(root_lock);

	ll_list = llist_del_all(&q->defer_list);
```

- Каждый отправитель сначала атомарно (`try_cmpxchg()`) кладёт свой skb
  в lock-free список `defer_list` qdisc.
- Если список был не пуст, значит, другой процессор уже его наполняет и
  сейчас возьмёт блокировку; он и поставит наш кадр в qdisc. Наш
  отправитель уходит сразу, не касаясь spinlock.
- Тот, кто положил первый элемент, берёт блокировку qdisc и забирает весь
  накопленный список разом. Число отложенных кадров ограничено
  `qdisc_max_burst` (1000).

Дальше, под блокировкой:

```c
// linux: net/core/dev.c
	if ((q->flags & TCQ_F_CAN_BYPASS) && !qdisc_qlen(q) &&
	    !llist_next(ll_list) && qdisc_run_begin(q)) {
		/*
		 * This is a work-conserving queue; there are no old skbs
		 * waiting to be sent out; and the qdisc is not running -
		 * xmit the skb directly.
		 */
...
		qdisc_bstats_update(q, skb);
		if (sch_direct_xmit(skb, q, dev, txq, root_lock, true))
			__qdisc_run(q);
		to_free2 = qdisc_run_end(q);
		rc = NET_XMIT_SUCCESS;
	} else {
		int count = 0;

		llist_for_each_entry_safe(skb, next, ll_list, ll_node) {
...
			rc = dev_qdisc_enqueue(skb, q, &to_free, txq);
			count++;
		}
		to_free2 = qdisc_run(q);
```

- Быстрый путь: если qdisc пуста, кадр один и qdisc разрешает обход
  (`TCQ_F_CAN_BYPASS` — у простых FIFO-дисциплин), кадр отправляется в
  драйвер напрямую через `sch_direct_xmit()`, минуя `enqueue` и `dequeue`.
- Иначе все кадры ставятся в qdisc через её `enqueue` (здесь `fq_codel`
  или `pfifo_fast` может отбросить кадр), и `qdisc_run()` начинает
  выталкивать их в драйвер. `qdisc_run_begin()` гарантирует, что
  выталкиванием занят только один процессор за раз: остальные просто
  ставят кадры в очередь.

Выталкивание ограничено квотой:

```c
// linux: net/sched/sch_generic.c
void __qdisc_run(struct Qdisc *q)
{
	int quota = READ_ONCE(net_hotdata.dev_tx_weight);
	int packets;

	while (qdisc_restart(q, &packets, quota)) {
		quota -= packets;
		if (quota <= 0) {
			if (q->flags & TCQ_F_NOLOCK)
				set_bit(__QDISC_STATE_MISSED, &q->state);
			else
				__netif_schedule(q);

			break;
		}
	}
}
```

`qdisc_restart()` достаёт кадр (`dequeue`) и передаёт драйверу через
`sch_direct_xmit()` → `dev_hard_start_xmit()` → `ndo_start_xmit()`. Если
драйвер ответил, что кольцо занято, или очередь устройства остановлена,
кадр возвращается в qdisc (requeue). После 64 кадров (`dev_tx_weight`)
процессор, пришедший сюда из чьего-то `send()`, перестаёт работать на
всех: `__netif_schedule()` ставит qdisc в per-CPU список `output_queue`
и поднимает softirq `NET_TX`, обработчик которого `net_tx_action()`
продолжит выталкивание. Это та же идея бюджета, что у `NET_RX`.

Посмотреть и сменить qdisc можно командой `tc`; замена требует прав
`CAP_NET_ADMIN`:

```text
# tc qdisc replace dev eth0 root fq_codel
# tc -s qdisc show dev eth0
qdisc fq_codel 8001: root refcnt 2 limit 10240p flows 1024 quantum 1514 target 5ms interval 100ms memory_limit 32Mb ecn drop_batch 64
 Sent 1873452 bytes 12034 pkt (dropped 0, overlimits 0 requeues 0)
 backlog 0b 0p requeues 0
  maxpacket 1514 drop_overlimit 0 new_flow_count 87 ecn_mark 0
  new_flows_len 0 old_flows_len 0
```

Здесь видны параметры CoDel (`target 5ms interval 100ms`), предел очереди
в 10240 кадров, число корзин потоков и счётчики: сколько отправлено,
сколько отброшено, сколько раз драйвер возвращал кадры (`requeues`),
сколько сейчас стоит в очереди (`backlog`).

### BQL и TSQ: сколько держать ниже qdisc

У qdisc есть слабое место: она управляет только тем, что ещё не ушло в
кольцо драйвера. Кольцо на 4096 дескрипторов, заполненное полноразмерными
кадрами, — это 6 МБ, то есть 5 мс на 10 Гбит/с и полсекунды на 100 Мбит/с.
Всё это время свежий пакет интерактивного соединения стоит в кольце за
чужими кадрами, и `fq_codel` ничего не может сделать. Поэтому ядро
ограничивает, сколько байтов может находиться в кольце одновременно.

BQL (Byte Queue Limits) делает это на уровне очереди устройства.
Драйвер сообщает `netdev_sent_queue()` при постановке кадра в кольцо (мы
видели этот вызов в e1000) и `netdev_completed_queue()` при освобождении
отправленных. Между ними BQL считает байты «в полёте» и останавливает
очередь (`netif_xmit_stopped()` станет истиной), когда их больше
динамического предела. Предел подстраивается так, чтобы карта никогда не
простаивала, но и очередь в кольце была минимальной; его видно в
`/sys/class/net/<устройство>/queues/tx-N/byte_queue_limits/`. Пока
очередь остановлена, кадры копятся в qdisc, где ими можно управлять.

TSQ (TCP Small Queues) делает то же на уровне сокета. В цикле
`tcp_write_xmit()` перед отправкой каждого skb вызывается
`tcp_small_queue_check()`:

```c
// linux: net/ipv4/tcp_output.c
static bool tcp_small_queue_check(struct sock *sk, const struct sk_buff *skb,
				  unsigned int factor)
{
	unsigned long limit;

	limit = max_t(unsigned long,
		      2 * skb->truesize,
		      READ_ONCE(sk->sk_pacing_rate) >> READ_ONCE(sk->sk_pacing_shift));
	limit = min_t(unsigned long, limit,
		      READ_ONCE(sock_net(sk)->ipv4.sysctl_tcp_limit_output_bytes));
	limit <<= factor;
...
	if (refcount_read(&sk->sk_wmem_alloc) > limit) {
```

`sk_wmem_alloc` — сколько памяти занимают skb этого сокета, уже
переданные вниз (в qdisc, в кольцо драйвера). Предел — примерно 1 мс
трафика при текущей скорости отправки (`sk_pacing_rate >> 10`), но не
меньше двух skb и не больше sysctl `tcp_limit_output_bytes` (4 МБ). Если
предел превышен, TCP перестаёт отправлять и ставит флаг; когда драйвер
освободит skb и `sk_wmem_alloc` уменьшится, деструктор skb
(`tcp_wfree()`) запланирует продолжение отправки. Без TSQ один
TCP-поток мог бы забить своими сегментами всю qdisc и кольцо.

### GSO и TSO: резать как можно позже

Мы видели, что TCP строит skb размером до 64 КиБ, хотя MSS для Ethernet —
1448 байтов. Такой «суперпакет» проходит весь стек — TCP, IP, netfilter,
qdisc — как один объект, а на сегменты по MSS режется в самом конце.
Если карта умеет TSO (TCP Segmentation Offload), режет она сама: драйвер
передаёт ей один большой буфер с шаблоном заголовков и размером сегмента
`gso_size`, и карта сама формирует сорок с лишним кадров, проставляя
номера последовательности и контрольные суммы. Если не умеет, ядро
режет в `validate_xmit_skb()` прямо перед драйвером — это GSO (Generic
Segmentation Offload), программная нарезка. Даже программная нарезка
выгодна: все уровни выше прошли один раз вместо сорока.

GSO — зеркальное отражение GRO. Вместе они делают так, что большая часть
стека работает с пакетами по 64 КиБ, а MTU сети остаётся 1500 байтов.
Предельные размеры видны в выводе `ip -d link`: `gso_max_size 65536`,
`gro_max_size 65536`; современные драйверы поддерживают BIG TCP с
пакетами до 512 КиБ (`tso_max_size 524280`).

### Завершение передачи

Когда карта отправила кадры, она поднимает прерывание, драйвер в NAPI
poll проходит по кольцу передачи, снимает отображения DMA и освобождает
skb функцией `napi_consume_skb()` или `dev_consume_skb_any()`. Освобождение
skb вызывает его деструктор: для пакета TCP — `tcp_wfree()`, который
вычитает `truesize` из `sk_wmem_alloc` и, если сокет был остановлен TSQ,
планирует отправку следующей порции. Освобождается клон; данные в
страницах остаются жить, пока на них ссылается оригинал в очереди
повторной передачи. Сам оригинал будет освобождён, когда придёт
подтверждение от получателя, и тогда уменьшится `sk_wmem_queued`,
освободится место в буфере отправки, и `sk_write_space` разбудит
задачу, ждущую в `send()`, или сообщит `epoll` о готовности `EPOLLOUT`.

## TCP изнутри

### Состояния соединения

TCP — протокол с соединением: прежде чем передавать данные, стороны
договариваются о начальных номерах последовательности и параметрах, а
после — согласованно закрывают соединение. Состояние каждой стороны
хранится в `sk->sk_state`, и набор состояний в ядре почти совпадает с
описанным в RFC 793:

```c
// linux: include/net/tcp_states.h
enum {
	TCP_ESTABLISHED = 1,
	TCP_SYN_SENT,
	TCP_SYN_RECV,
	TCP_FIN_WAIT1,
	TCP_FIN_WAIT2,
	TCP_TIME_WAIT,
	TCP_CLOSE,
	TCP_CLOSE_WAIT,
	TCP_LAST_ACK,
	TCP_LISTEN,
	TCP_CLOSING,	/* Now a valid state */
	TCP_NEW_SYN_RECV,
	TCP_BOUND_INACTIVE, /* Pseudo-state for inet_diag */

	TCP_MAX_STATES	/* Leave at the end! */
};
```

Числовые значения — те, что мы видели в колонке `st` файла
`/proc/net/tcp` (`0A` = 10 = `TCP_LISTEN`). Два последних состояния —
особенности Linux. `TCP_NEW_SYN_RECV` — состояние облегчённого объекта
«запрос на соединение», о нём ниже. `TCP_BOUND_INACTIVE` — псевдосостояние
для диагностики сокетов, которые привязаны `bind()`, но ещё не слушают и
не подключены.

```text
  клиент                                            сервер
  CLOSE                                             CLOSE
    │ connect()                                       │ listen()
    ↓                         SYN                     ↓
  SYN_SENT  ─────────────────────────────────→      LISTEN ─→ запрос NEW_SYN_RECV
            ←─────────────────────────────────         в SYN queue
                            SYN+ACK
    ↓                         ACK
  ESTABLISHED ───────────────────────────────→      новый сокет ESTABLISHED
                                                    в accept queue → accept()
     ... данные в обе стороны ...
    │ close()                 FIN
    ↓         ───────────────────────────────→
  FIN_WAIT1                                         CLOSE_WAIT
            ←───────────────────────────────          │ (приложение читает EOF)
  FIN_WAIT2                   ACK                     │ close()
            ←───────────────────────────────          ↓
                              FIN                   LAST_ACK
  TIME_WAIT ───────────────────────────────→
    │ 60 с                    ACK                   CLOSE
    ↓
  CLOSE
```

### Установление соединения: SYN queue и accept queue

Клиентская сторона проста. `connect()` вызывает `tcp_v4_connect()`: она
находит маршрут к серверу, выбирает локальный адрес и эфемерный порт
(перебором из диапазона `net.ipv4.ip_local_port_range` с проверкой по
`bhash` и `ehash`), вычисляет начальный номер последовательности,
переводит сокет в `SYN_SENT`, вставляет его в `ehash` и отправляет SYN
функцией `tcp_connect()`. Блокирующий `connect()` засыпает до перехода в
`ESTABLISHED` или ошибки; неблокирующий сразу возвращает `EINPROGRESS`.
SYN повторяется по таймеру с начальным RTO в 1 секунду
(`TCP_TIMEOUT_INIT`). В ядре 7.0 RTO для SYN не удваивается сразу:
`tcp_retransmit_timer()` оставляет его равным секунде, пока число
сработавших таймеров не превысит sysctl `tcp_syn_linear_timeouts` (4).
Получается последовательность таймаутов 1, 1, 1, 1, 1, 2, 4, 8 … секунд:
SYN уходит на 0-й, 1-й, 2-й, 3-й, 4-й и 5-й секундах, затем на 7-й, 11-й
и так далее. Всего для `SYN_SENT` разрешено `tcp_syn_retries` (6) плюс
`tcp_syn_linear_timeouts` (4) повторов, и ошибка `ETIMEDOUT` возникает
через 1 · 5 + 2 + 4 + 8 + 16 + 32 + 64 = 131 секунду. Линейное начало
сделано ради быстрого восстановления после единичной потери SYN: при
чистом удвоении третья попытка уходила бы только через 3 секунды после
первой.

Серверная сторона интереснее. Слушающий сокет получает SYN, и прежде,
чем соединение попадёт к `accept()`, ему нужно пройти две очереди.
Ранние реализации создавали полноценный сокет уже по приходу SYN, и это
делало их беззащитными перед SYN flood: атакующий шлёт поток SYN с
поддельных адресов, сервер на каждый выделяет большой объект и ждёт
ответа, которого не будет. Linux при приходе SYN создаёт лишь
облегчённый объект `struct request_sock` (для TCP — `tcp_request_sock`,
несколько сотен байтов) в состоянии `TCP_NEW_SYN_RECV` и вставляет его
прямо в `ehash`, как обычное соединение. Совокупность таких запросов
называют SYN queue. Полноценный сокет создаётся только при приходе
третьего сегмента рукопожатия, ACK, и ставится в accept queue слушающего
сокета — очередь `icsk_accept_queue`, откуда его забирает `accept()`.

Обработка SYN — в `tcp_conn_request()`:

```c
// linux: net/ipv4/tcp_input.c
	if (!isn) {
		syncookies = READ_ONCE(net->ipv4.sysctl_tcp_syncookies);

		if (syncookies == 2 || inet_csk_reqsk_queue_is_full(sk)) {
			want_cookie = tcp_syn_flood_action(sk,
							   rsk_ops->slab_name);
			if (!want_cookie)
				goto drop;
		}
	}

	if (sk_acceptq_is_full(sk)) {
		NET_INC_STATS(sock_net(sk), LINUX_MIB_LISTENOVERFLOWS);
		goto drop;
	}

	req = inet_reqsk_alloc(rsk_ops, sk, !want_cookie);
	if (!req)
		goto drop;
```

- `isn` не ноль, только если SYN пришёл на место соединения в TIME_WAIT
  и его разрешено переиспользовать; такие SYN проходят без проверок
  очередей.
- Если SYN queue переполнена (`inet_csk_reqsk_queue_is_full()`), ядро
  либо отбрасывает SYN, либо — при `tcp_syncookies` = 1, значение по
  умолчанию, — переходит на SYN cookies. С cookie сервер вообще не
  хранит запрос: всё, что нужно для создания соединения (MSS, хеш
  адресов и портов, время), закодировано в начальном номере
  последовательности SYN+ACK. Клиент вернёт этот номер плюс один в своём
  ACK, и сервер восстановит запрос из него. Значение 2 включает cookies
  всегда.
- Если переполнена accept queue (`sk_acceptq_is_full()`), SYN
  отбрасывается молча, и счётчик `ListenOverflows` растёт. Клиент
  повторит SYN через секунду; возможно, к тому времени приложение
  разгребёт очередь.

Обе проверки сравнивают с одним числом — `sk_max_ack_backlog`, тем самым
`backlog` из `listen(fd, backlog)`:

```c
// linux: include/net/sock.h
static inline bool sk_acceptq_is_full(const struct sock *sk)
{
	return READ_ONCE(sk->sk_ack_backlog) > READ_ONCE(sk->sk_max_ack_backlog);
}
```

```c
// linux: include/net/inet_connection_sock.h
static inline int inet_csk_reqsk_queue_is_full(const struct sock *sk)
{
	return inet_csk_reqsk_queue_len(sk) > READ_ONCE(sk->sk_max_ack_backlog);
}
```

Сравнение строгое: очередь считается полной, когда в ней больше
`backlog` элементов. Значит, accept queue вмещает `backlog + 1`
соединение — деталь, которую мы сейчас проверим. Сам `backlog`
ограничен сверху sysctl `net.core.somaxconn` (4096 по умолчанию) ещё в
системном вызове:

```c
// linux: net/socket.c
int __sys_listen_socket(struct socket *sock, int backlog)
{
	int somaxconn, err;

	somaxconn = READ_ONCE(sock_net(sock->sk)->core.sysctl_somaxconn);
	if ((unsigned int)backlog > somaxconn)
		backlog = somaxconn;
```

Если проверки пройдены, `tcp_conn_request()` заполняет запрос (опции
SYN: MSS, масштаб окна, SACK, timestamps), вычисляет начальный номер
последовательности как криптографический хеш четвёрки адресов и портов
с секретом и временем (чтобы номера нельзя было угадать), вставляет запрос
в `ehash` функцией `inet_csk_reqsk_queue_hash_add()`, запускает таймер
повтора SYN+ACK и отправляет SYN+ACK.

Когда приходит ACK, `tcp_v4_rcv()` находит в `ehash` запрос в состоянии
`TCP_NEW_SYN_RECV` (это ветка, которую мы видели при разборе поиска) и
вызывает `tcp_check_req()`. Та проверяет номер подтверждения и вызывает
`syn_recv_sock`, для IPv4 — `tcp_v4_syn_recv_sock()`: создаётся
полноценный `tcp_sock` — клон слушающего сокета с параметрами из
запроса, — вставляется в `ehash` на место запроса и добавляется в
accept queue (`inet_csk_reqsk_queue_add()`). Если accept queue к этому
моменту переполнилась, по умолчанию (`tcp_abort_on_overflow` = 0) ACK
просто игнорируется: клиент считает соединение установленным, а сервер
дождётся повтора и попробует снова. Затем вызывается `sk_data_ready`
слушающего сокета, и `accept()` или `epoll` просыпаются.

`accept()` (`inet_csk_accept()`) забирает первый сокет из accept queue.
Только сейчас у соединения появляются `struct socket` и файл: до этого
оно жило как `struct sock`, принимало данные в свою очередь и даже
подтверждало их.

### Очереди `listen()` на практике

Программа `backlog` создаёт слушающий сокет с маленьким `backlog`,
никогда не вызывает `accept()` и подключает к нему восемь
неблокирующих клиентов. Потом она смотрит на состояние каждого клиента и
на заполнение accept queue через `TCP_INFO`.

```c
{{#include ../../examples/21-networking/backlog.c:main}}
```

Для слушающего сокета `tcp_get_info()` заполняет два поля особым
образом — это видно в коде:

```c
// linux: net/ipv4/tcp.c
	if (info->tcpi_state == TCP_LISTEN) {
		/* listeners aliased fields :
		 * tcpi_unacked -> Number of children ready for accept()
		 * tcpi_sacked  -> max backlog
		 */
		info->tcpi_unacked = READ_ONCE(sk->sk_ack_backlog);
		info->tcpi_sacked = READ_ONCE(sk->sk_max_ack_backlog);
		return;
	}
```

Те же два числа `ss` показывает для слушающих сокетов в колонках
`Recv-Q` и `Send-Q`. Запустим программу, сбросив перед этим счётчики
`nstat`:

```text
$ nstat -n
$ examples/21-networking/build/backlog 3 8
listen(fd, 3): accept queue 4 of max 3
client 0: ESTABLISHED retransmits=0
client 1: ESTABLISHED retransmits=0
client 2: ESTABLISHED retransmits=0
client 3: ESTABLISHED retransmits=0
client 4: SYN_SENT    retransmits=0
client 5: SYN_SENT    retransmits=0
client 6: SYN_SENT    retransmits=0
client 7: SYN_SENT    retransmits=0
$ nstat | grep -i listen
TcpExtListenOverflows           4                  0.0
TcpExtListenDrops               4                  0.0
```

- В accept queue четыре соединения при `backlog` = 3 — это и есть
  строгое сравнение `>` в `sk_acceptq_is_full()`.
- Первые четыре клиента полностью установили соединение, хотя сервер ни
  разу не вызвал `accept()`: рукопожатие целиком выполняет ядро. Клиент
  может даже отправить данные — они лягут в очередь приёма ещё не
  принятого сокета.
- Пятый и следующие клиенты остались в `SYN_SENT`: их SYN были отброшены
  проверкой `sk_acceptq_is_full()`, и каждый такой SYN увеличил
  `ListenOverflows` (и общий счётчик `ListenDrops`). Повторов
  (`retransmits`) ещё нет, потому что прошло меньше секунды; если бы
  сервер вызвал `accept()`, клиенты, повторив SYN, подключились бы.
  Если подождать дольше, повторы видны:

```text
$ examples/21-networking/build/backlog 3 6 1500 | tail -2
client 4: SYN_SENT    retransmits=1
client 5: SYN_SENT    retransmits=1
$ examples/21-networking/build/backlog 3 6 3500 | tail -2
client 4: SYN_SENT    retransmits=3
client 5: SYN_SENT    retransmits=3
```

За 3,5 секунды — три повтора: SYN повторяется каждую секунду, это
линейные таймауты, о которых говорилось выше.

Отсюда практический вывод: при всплеске подключений маленький `backlog`
превращается в задержку по секунде на каждый повтор SYN у клиентов, а
`ListenOverflows` в `nstat` — главный признак того, что приложение не
успевает вызывать `accept()`.

### Номера последовательности и повторная передача

TCP нумерует не сегменты, а байты. У каждой стороны свой 32-битный
счётчик, начинающийся со случайного начального номера; номер
последовательности в заголовке сегмента — номер его первого байта данных
(SYN и FIN тоже занимают по одному номеру). Получатель отвечает полем
подтверждения: номер следующего байта, который он ждёт, — все байты до
него получены. Подтверждение кумулятивное: одно ACK подтверждает
всё, что было раньше.

На стороне отправителя `tcp_sock` хранит три главные границы:
`snd_una` — первый неподтверждённый байт, `snd_nxt` — следующий байт,
который будет отправлен впервые, и `write_seq` — конец данных,
записанных приложением. Байты между `snd_una` и `snd_nxt` находятся «в
полёте» и лежат в очереди повторной передачи `tcp_rtx_queue` — это
красно-чёрное дерево skb, упорядоченное по номерам последовательности.
Байты между `snd_nxt` и `write_seq` ещё в `sk_write_queue`. Получатель
хранит `rcv_nxt` — следующий ожидаемый байт; сегменты, пришедшие с
опережением (out of order), он кладёт в отдельное дерево
`out_of_order_queue` и подтверждает пока только `rcv_nxt`, а когда
дыра заполнится, переносит их в очередь приёма.

Если подтверждение не пришло, сегмент нужно отправить повторно. Когда?
Слишком рано — лишние повторы и ложные сигналы перегрузки, слишком
поздно — простой. TCP измеряет RTT (round-trip time) — время от отправки
сегмента до его подтверждения — и вычисляет по измерениям таймаут
повторной передачи RTO. Это алгоритм Джейкобсона из RFC 6298:

```c
// linux: net/ipv4/tcp_input.c
	if (srtt != 0) {
		m -= (srtt >> 3);	/* m is now error in rtt est */
		srtt += m;		/* rtt = 7/8 rtt + 1/8 new */
		if (m < 0) {
			m = -m;		/* m is now abs(error) */
			m -= (tp->mdev_us >> 2);   /* similar update on mdev */
...
			if (m > 0)
				m >>= 3;
		} else {
			m -= (tp->mdev_us >> 2);   /* similar update on mdev */
		}
		tp->mdev_us += m;		/* mdev = 3/4 mdev + 1/4 new */
```

- `srtt_us` хранит сглаженный RTT, умноженный на 8, поэтому `srtt >> 3`
  — сам сглаженный RTT, а `srtt += m` с `m = измерение − srtt/8`
  реализует экспоненциальное среднее с весом 1/8 нового измерения без
  деления.
- `mdev_us` — среднее отклонение, умноженное на 4, с весом 1/4. Ветка
  `m < 0` — отличие Linux от RFC: если RTT уменьшился, отклонение
  обновляется в 8 раз слабее, иначе резкое улучшение RTT парадоксально
  увеличивало бы RTO.

Из оценок получается RTO:

```c
// linux: include/net/tcp.h
static inline u32 __tcp_set_rto(const struct tcp_sock *tp)
{
	return usecs_to_jiffies((tp->srtt_us >> 3) + tp->rttvar_us);
}
```

Это RTT плюс четыре отклонения (`rttvar_us` хранит учетверённое
отклонение), но не меньше `TCP_RTO_MIN` — 200 мс. Нижняя граница
нужна потому, что получатель может задержать подтверждение до 200 мс
(delayed ACK, ниже), и более короткий RTO давал бы ложные повторы. Мы
увидим `rto=201ms` в выводе программы на loopback, где RTT — десятки
микросекунд.

Если RTO истёк, `tcp_retransmit_timer()` повторяет первый
неподтверждённый сегмент, переводит соединение в состояние потерь
(`tcp_enter_loss()`, окно перегрузки падает до одного сегмента) и
удваивает RTO (`icsk_rto << 1`, до 120 секунд). После `tcp_retries2`
(15) повторов подряд соединение разрывается с ошибкой `ETIMEDOUT` —
это примерно 15 минут.

Ждать RTO при каждой потере было бы слишком медленно, поэтому основной
механизм обнаружения потерь — по подтверждениям. Если сегмент потерян, а
следующие дошли, получатель на каждый из них повторяет одно и то же
подтверждение (duplicate ACK) и в опции SACK (selective acknowledgment)
перечисляет диапазоны, которые получил сверх `rcv_nxt`. Отправитель
видит дыру и повторяет её, не дожидаясь таймера: классический fast
retransmit срабатывает после трёх duplicate ACK
(`TCP_FASTRETRANS_THRESH`), а в современном Linux основной алгоритм —
RACK (`tcp_recovery` = `TCP_RACK_LOSS_DETECTION`): сегмент считается
потерянным, если подтверждён сегмент, отправленный заметно позже него.
Последний сегмент серии, за которым ничего не идёт, страхует TLP (tail
loss probe): если подтверждения нет примерно через два RTT, отправляется
пробный сегмент, чтобы вызвать SACK и не ждать полного RTO.

### Окно получателя и flow control

Получатель объявляет в каждом сегменте окно — 16-битное поле заголовка:
сколько байтов, начиная с номера подтверждения, он готов принять.
Отправитель не может отправить байт за правым краем окна:

```c
// linux: include/net/tcp.h
static inline u32 tcp_wnd_end(const struct tcp_sock *tp)
{
	return tp->snd_una + tp->snd_wnd;
}
```

```c
// linux: net/ipv4/tcp_output.c
static bool tcp_snd_wnd_test(const struct tcp_sock *tp,
			     const struct sk_buff *skb,
			     unsigned int cur_mss)
{
	u32 end_seq = TCP_SKB_CB(skb)->end_seq;

	if (skb->len > cur_mss)
		end_seq = TCP_SKB_CB(skb)->seq + cur_mss;

	return !after(end_seq, tcp_wnd_end(tp));
}
```

Правый край окна — `snd_una + snd_wnd`: окно отсчитывается от первого
неподтверждённого байта. Проверка смотрит на конец первого сегмента
skb (если skb длиннее MSS, его можно отправить по частям). `after()` —
сравнение 32-битных номеров по модулю 2^32: номера переполняются и
начинаются с нуля, поэтому обычное `>` здесь было бы ошибкой.

16 битов поля ограничивают окно 64 КиБ, а на канале 1 Гбит/с с RTT
100 мс в полёте должно быть 12 МБ. Поэтому при установлении соединения
стороны договариваются об опции window scaling: значение поля окна
сдвигается влево на `rcv_wscale` битов (до 14). Масштаб выбирается один
раз, в `tcp_select_initial_window()`, по наибольшему возможному буферу —
большему из `tcp_rmem[2]` и `net.core.rmem_max`. В нашей системе это
`tcp_rmem[2]` = 32 МиБ, `ilog2(33554432) − 15` = 10, и мы увидим
`rcv_wscale=10`.

Какое окно объявить, решает `tcp_select_window()`:

```c
// linux: net/ipv4/tcp_output.c
	cur_win = tcp_receive_window(tp);
	new_win = __tcp_select_window(sk);
	if (new_win < cur_win) {
...
		if (!READ_ONCE(net->ipv4.sysctl_tcp_shrink_window) || !tp->rx_opt.rcv_wscale) {
			/* Never shrink the offered window */
			if (new_win == 0)
				NET_INC_STATS(net, LINUX_MIB_TCPWANTZEROWINDOWADV);
			new_win = ALIGN(cur_win, 1 << tp->rx_opt.rcv_wscale);
		}
	}

	tp->rcv_wnd = new_win;
	tp->rcv_wup = tp->rcv_nxt;
...
	/* RFC1323 scaling applied */
	new_win >>= tp->rx_opt.rcv_wscale;
```

- `__tcp_select_window()` вычисляет окно из свободного места в буфере
  приёма: `sk_rcvbuf` минус то, что уже занято в очереди, с поправкой
  на отношение полезных данных к `truesize` (поле `scaling_ratio`:
  ядро наблюдает, какую долю `truesize` реально составляют данные, и
  переводит байты памяти в байты окна).
- Окно нельзя сужать: если отправитель уже имел право послать байты до
  старого правого края, новое окно не может отнять это право, иначе
  уже отправленные сегменты оказались бы за окном. Поэтому, если новое
  окно меньше текущего, объявляется текущее (сдвинутый левый край
  уменьшает его естественным образом). Только sysctl `tcp_shrink_window`
  разрешает сужение.
- Перед записью в заголовок окно сдвигается вправо на `rcv_wscale`.

Если приложение-получатель не читает, очередь приёма растёт, свободное
место в буфере исчезает, и окно доходит до нуля. Отправитель с нулевым
окном останавливается и периодически шлёт зондирующие сегменты (zero
window probe), чтобы узнать, не открылось ли окно, — их считает
`tcpi_probes`. Посмотрим на это в программе `tcpwin`: получатель
принимает соединение и не читает, а отправитель пишет в неблокирующем
режиме, пока `send()` не вернёт `EAGAIN`. Ioctl `SIOCOUTQ` показывает,
сколько байтов лежит в очереди отправки (неподтверждённые и
неотправленные), `SIOCINQ` — сколько непрочитанных байтов в очереди
приёма.

```c
{{#include ../../examples/21-networking/tcpwin.c:main}}
```

```text
$ examples/21-networking/build/tcpwin
after connect:
  sender:   SIOCOUTQ=0        sk_sndbuf=2626560  snd_wnd=65483    cwnd=10 probes=0
  receiver: SIOCINQ=0         sk_rcvbuf=131072   rcv_wnd=65483    rcv_wscale=10

send() returned EAGAIN after 2625024 bytes
receiver does not read:
  sender:   SIOCOUTQ=2496512  sk_sndbuf=2626560  snd_wnd=0        cwnd=10 probes=0
  receiver: SIOCINQ=128512    sk_rcvbuf=131072   rcv_wnd=0        rcv_wscale=10

receiver read 2625024 bytes
after draining:
  sender:   SIOCOUTQ=0        sk_sndbuf=2626560  snd_wnd=68608    cwnd=10 probes=0
  receiver: SIOCINQ=0         sk_rcvbuf=216536   rcv_wnd=68608    rcv_wscale=10
```

Разберём, где оказались 2,6 МБ, которые приняло ядро.

- Получатель принял 128512 байтов — почти весь свой `sk_rcvbuf` в
  131072 байта — и объявил нулевое окно. Начальное окно было 65483 —
  ровно один MSS loopback: `tcp_select_initial_window()` округляет
  начальное окно вниз до кратного MSS.
- Остальные 2496512 байтов лежат в очереди отправки отправителя и ждут
  открытия окна. `send()` вернул `EAGAIN`, когда очередь достигла
  `sk_sndbuf`.
- `sk_sndbuf` отправителя после `connect()` равен 2626560, хотя по
  умолчанию он был 16384. Это работа `tcp_sndbuf_expand()`, о ней — в
  следующем подразделе.
- После того как получатель прочитал всё, окно открылось, отправитель
  дослал данные, и очереди опустели. Буфер приёма получателя вырос до
  216536 байтов: это autotuning, который тоже разберём ниже.
- Зондов (`probes`) ноль: на loopback зонд и ответ на него проходят мгновенно,
  а счётчик считает только зонды, оставшиеся без ответа.

### Буферы и autotuning

Размеры буферов определяют производительность TCP напрямую. Чтобы канал
был загружен, отправитель должен держать в полёте объём, равный
произведению полосы на задержку (bandwidth-delay product, BDP), а
значит, буфер отправки (где лежат неподтверждённые данные) и окно
получателя (зависящее от буфера приёма) должны быть не меньше BDP.
Буферы с запасом на все случаи расходовали бы память на каждое из
тысяч соединений, поэтому Linux подстраивает их для каждого соединения
сам — это autotuning. Пределы задают три числа sysctl `tcp_rmem` и
`tcp_wmem`: минимум, начальное значение, максимум.

Буфер отправки растёт в `tcp_sndbuf_expand()`, которая вызывается при
установлении соединения и при росте окна перегрузки:

```c
// linux: net/ipv4/tcp_input.c
static void tcp_sndbuf_expand(struct sock *sk)
{
	const struct tcp_sock *tp = tcp_sk(sk);
	const struct tcp_congestion_ops *ca_ops = inet_csk(sk)->icsk_ca_ops;
	int sndmem, per_mss;
	u32 nr_segs;

	/* Worst case is non GSO/TSO : each frame consumes one skb
	 * and skb->head is kmalloced using power of two area of memory
	 */
	per_mss = max_t(u32, tp->rx_opt.mss_clamp, tp->mss_cache) +
		  MAX_TCP_HEADER +
		  SKB_DATA_ALIGN(sizeof(struct skb_shared_info));

	per_mss = roundup_pow_of_two(per_mss) +
		  SKB_DATA_ALIGN(sizeof(struct sk_buff));

	nr_segs = max_t(u32, TCP_INIT_CWND, tcp_snd_cwnd(tp));
	nr_segs = max_t(u32, nr_segs, tp->reordering + 1);

	/* Fast Recovery (RFC 5681 3.2) :
	 * Cubic needs 1.7 factor, rounded to 2 to include
	 * extra cushion (application might react slowly to EPOLLOUT)
	 */
	sndmem = ca_ops->sndbuf_expand ? ca_ops->sndbuf_expand(sk) : 2;
	sndmem *= nr_segs * per_mss;

	if (sk->sk_sndbuf < sndmem)
		WRITE_ONCE(sk->sk_sndbuf,
			   min(sndmem, READ_ONCE(sock_net(sk)->ipv4.sysctl_tcp_wmem[2])));
}
```

Логика: буфер должен вместить два окна перегрузки сегментов (во время
восстановления после потери отправитель продолжает слать новые данные,
пока старые ждут повтора), и каждый сегмент оценивается в худшем случае
— как отдельный skb с буфером, округлённым до степени двойки. Подставим
loopback: MSS 65483 + `MAX_TCP_HEADER` 320 + 320 = 66123, округление
даёт 131072, плюс 256 на `struct sk_buff` — 131328 байтов на сегмент;
окно перегрузки 10 сегментов, множитель 2: 131328 × 10 × 2 = 2626560 —
ровно то, что показала программа.

Буфер приёма растёт по-другому: ядро измеряет, сколько данных
приложение действительно забирает за один RTT, и держит буфер с
запасом относительно этого темпа (DRS, dynamic right-sizing). Измерение
делает `tcp_rcv_space_adjust()`, которая вызывается при каждом чтении:

```c
// linux: net/ipv4/tcp_input.c
	time = tcp_stamp_us_delta(tp->tcp_mstamp, tp->rcvq_space.time);
	if (time < (tp->rcv_rtt_est.rtt_us >> 3))
		return;

	/* Number of bytes copied to user in last RTT */
	copied = tp->copied_seq - tp->rcvq_space.seq;
	/* Number of bytes in receive queue. */
	inq = tp->rcv_nxt - tp->copied_seq;
	copied -= inq;
	if (copied <= tp->rcvq_space.space)
		goto new_measure;

	trace_tcp_rcvbuf_grow(sk, time);

	tcp_rcvbuf_grow(sk, copied);
```

Раз в RTT получателя (`rcv_rtt_est` — оценка RTT на стороне получателя,
по временным меткам или по времени между окнами) функция смотрит, сколько
байтов прочитано за этот интервал. Если больше, чем в прошлый раз,
`tcp_rcvbuf_grow()` увеличивает `sk_rcvbuf` так, чтобы окно вмещало
вдвое больше прочитанного плюс запас на рост темпа отправителя, но не
больше `tcp_rmem[2]`. На очень коротких RTT (меньше sysctl
`tcp_rcvbuf_low_rtt`) запас уменьшается пропорционально RTT: такому
соединению большой буфер не нужен, а память и кэш процессора он
расходовал бы. Если приложение задало `SO_RCVBUF` или `SO_SNDBUF` явно,
autotuning для этого буфера выключается (флаги `SOCK_RCVBUF_LOCK`,
`SOCK_SNDBUF_LOCK` в `sk_userlocks`) — поэтому ручная установка буферов
часто делает только хуже.

### Congestion control: окно перегрузки

Окно получателя защищает получателя, но не сеть. Если отправитель на
10 Гбит/с отправляет получателю за каналом на 100 Мбит/с, окно
получателя может быть огромным, а очередь маршрутизатора перед узким
каналом переполнится, и пакеты начнут теряться у всех, кто через него
идёт. В 1986 году интернет пережил именно такой коллапс: пропускная
способность падала в тысячу раз, потому что повторы потерянных
сегментов забивали сеть ещё сильнее. Ответом стал congestion control
Ван Джейкобсона: отправитель ведёт собственную оценку допустимого
объёма данных в полёте — окно перегрузки cwnd (congestion window) — и
отправляет не больше минимума из cwnd и окна получателя.

В Linux cwnd считается в сегментах, и проверку делает
`tcp_cwnd_test()` в цикле `tcp_write_xmit()`:

```c
// linux: net/ipv4/tcp_output.c
static u32 tcp_cwnd_test(const struct tcp_sock *tp)
{
	u32 in_flight, cwnd, halfcwnd;

	in_flight = tcp_packets_in_flight(tp);
	cwnd = tcp_snd_cwnd(tp);
	if (in_flight >= cwnd)
		return 0;

	/* For better scheduling, ensure we have at least
	 * 2 GSO packets in flight.
	 */
	halfcwnd = max(cwnd >> 1, 1U);
	return min(halfcwnd, cwnd - in_flight);
}
```

`tcp_packets_in_flight()` — сегменты в полёте: отправленные минус
подтверждённые SACK и признанные потерянными плюс повторно отправленные.
Функция возвращает, сколько сегментов можно отправить сейчас, но не
больше половины окна за раз: так данные уходят хотя бы двумя пачками
GSO, а не одной огромной.

Сам цикл `tcp_write_xmit()` соединяет все проверки, которые мы
обсуждали:

```c
// linux: net/ipv4/tcp_output.c
	while ((skb = tcp_send_head(sk))) {
...
		if (tcp_pacing_check(sk))
			break;

		cwnd_quota = tcp_cwnd_test(tp);
		if (!cwnd_quota) {
			if (push_one == 2)
				/* Force out a loss probe pkt. */
				cwnd_quota = 1;
			else
				break;
		}
...
		if (unlikely(!tcp_snd_wnd_test(tp, skb, mss_now))) {
			is_rwnd_limited = true;
			break;
		}

		if (tso_segs == 1) {
			if (unlikely(!tcp_nagle_test(tp, skb, mss_now,
						     (tcp_skb_is_last(sk, skb) ?
						      nonagle : TCP_NAGLE_PUSH))))
				break;
...
		if (tcp_small_queue_check(sk, skb, 0))
			break;
...
		if (unlikely(tcp_transmit_skb(sk, skb, 1, gfp)))
			break;
```

Для очередного skb из очереди отправки по порядку проверяются: pacing
(не пора ли по расписанию, если алгоритм задаёт темп отправки), окно
перегрузки, окно получателя, алгоритм Нейгла для маленьких сегментов,
TSQ — и только потом `tcp_transmit_skb()`. Любая неудача прерывает
цикл: отправка продолжится, когда придёт подтверждение, сработает
таймер или драйвер освободит skb.

Как меняется cwnd, решает алгоритм congestion control. Классическая
схема Reno состоит из двух фаз. В начале соединения или после RTO идёт
slow start: cwnd увеличивается на число подтверждённых сегментов, то
есть удваивается за каждый RTT, пока не достигнет порога `snd_ssthresh`.
Дальше — congestion avoidance: cwnd растёт на один сегмент за RTT.
При потере cwnd уменьшается вдвое (это аддитивный рост и
мультипликативное уменьшение, AIMD). Код Reno в Linux дословно повторяет
эту схему:

```c
// linux: net/ipv4/tcp_cong.c
__bpf_kfunc u32 tcp_slow_start(struct tcp_sock *tp, u32 acked)
{
	u32 cwnd = min(tcp_snd_cwnd(tp) + acked, tp->snd_ssthresh);

	acked -= cwnd - tcp_snd_cwnd(tp);
	tcp_snd_cwnd_set(tp, min(cwnd, tp->snd_cwnd_clamp));

	return acked;
}
...
__bpf_kfunc void tcp_reno_cong_avoid(struct sock *sk, u32 ack, u32 acked)
{
	struct tcp_sock *tp = tcp_sk(sk);

	if (!tcp_is_cwnd_limited(sk))
		return;

	/* In "safe" area, increase. */
	if (tcp_in_slow_start(tp)) {
		acked = tcp_slow_start(tp, acked);
		if (!acked)
			return;
	}
	/* In dangerous area, increase slowly. */
	tcp_cong_avoid_ai(tp, tcp_snd_cwnd(tp), acked);
}
...
/* Slow start threshold is half the congestion window (min 2) */
__bpf_kfunc u32 tcp_reno_ssthresh(struct sock *sk)
{
	const struct tcp_sock *tp = tcp_sk(sk);

	return max(tcp_snd_cwnd(tp) >> 1U, 2U);
}
```

- `tcp_slow_start()` прибавляет к cwnd число подтверждённых сегментов
  `acked`, но не выше `snd_ssthresh`, и возвращает остаток, который не
  поместился: если порог пройден посреди одного подтверждения, остаток
  уйдёт в congestion avoidance.
- `tcp_is_cwnd_limited()` — важная проверка: cwnd растёт, только если
  отправитель действительно упирался в него. Если приложение пишет
  медленно или мешает окно получателя, рост cwnd ничего не значит, и
  накапливать его нельзя.
- `tcp_cong_avoid_ai()` копит подтверждения в `snd_cwnd_cnt` и
  увеличивает cwnd на 1, когда их накопится `w` = cwnd, — то есть на один
  сегмент за окно, за RTT.
- `tcp_reno_ssthresh()` вызывается при обнаружении потери: порог
  становится половиной cwnd, и после восстановления cwnd начинает с
  него.

Начальное окно — `TCP_INIT_CWND` = 10 сегментов (RFC 6928): новое
соединение может сразу отправить около 14 КиБ на Ethernet, не дожидаясь
подтверждений, — этого хватает, чтобы небольшие ответы HTTP уходили за
один RTT. Мы видели `cwnd=10` в выводе `tcpwin` сразу после `connect()`.

### CUBIC, BBR и сменные алгоритмы

Reno растёт на один сегмент за RTT, и на канале с большим BDP после
потери ему нужны минуты, чтобы вернуться к полному окну. Поэтому
алгоритм в Linux сменный. Интерфейс — `struct tcp_congestion_ops`:

```c
// linux: include/net/tcp.h
struct tcp_congestion_ops {
/* fast path fields are put first to fill one cache line */

	/* A congestion control (CC) must provide one of either:
	 *
	 * (a) a cong_avoid function, if the CC wants to use the core TCP
	 *     stack's default functionality to implement a "classic"
	 *     (Reno/CUBIC-style) response to packet loss, RFC3168 ECN,
	 *     idle periods, pacing rate computations, etc.
	 *
	 * (b) a cong_control function, if the CC wants custom behavior and
	 *      complete control of all congestion control behaviors.
	 */
	/* (a) "classic" response: calculate new cwnd.
	 */
	void (*cong_avoid)(struct sock *sk, u32 ack, u32 acked);
	/* (b) "custom" response: call when packets are delivered to update
	 * cwnd and pacing rate, after all the ca_state processing.
	 */
	void (*cong_control)(struct sock *sk, u32 ack, int flag, const struct rate_sample *rs);

	/* return slow start threshold (required) */
	u32 (*ssthresh)(struct sock *sk);
```

Комментарий описывает два типа алгоритмов. Классические реализуют
`cong_avoid` (как увеличивать cwnd при подтверждениях) и `ssthresh`
(каким сделать порог при потере), а реакцию на потери, восстановление и
pacing берёт на себя общий код. Алгоритмы, основанные на модели канала,
реализуют `cong_control` и полностью управляют и cwnd, и темпом
отправки `sk_pacing_rate`.

CUBIC, алгоритм по умолчанию с 2006 года, — классический:

```c
// linux: net/ipv4/tcp_cubic.c
__bpf_kfunc static u32 cubictcp_recalc_ssthresh(struct sock *sk)
{
	const struct tcp_sock *tp = tcp_sk(sk);
	struct bictcp *ca = inet_csk_ca(sk);

	ca->epoch_start = 0;	/* end of epoch */

	/* Wmax and fast convergence */
	if (tcp_snd_cwnd(tp) < ca->last_max_cwnd && fast_convergence)
		ca->last_max_cwnd = (tcp_snd_cwnd(tp) * (BICTCP_BETA_SCALE + beta))
			/ (2 * BICTCP_BETA_SCALE);
	else
		ca->last_max_cwnd = tcp_snd_cwnd(tp);

	return max((tcp_snd_cwnd(tp) * beta) / BICTCP_BETA_SCALE, 2U);
}
```

- При потере CUBIC уменьшает окно не вдвое, а до `beta` = 717/1024 ≈ 0,7
  от текущего.
- Он запоминает окно, при котором случилась потеря, — `last_max_cwnd`
  (W_max). Дальше cwnd растёт по кубической функции времени с момента
  потери: быстро, пока далеко до W_max, плавно вблизи W_max (там,
  вероятно, и есть предел канала) и снова быстро за ним, исследуя, не
  освободилась ли полоса. Рост зависит от времени, а не от числа RTT,
  поэтому соединения с разным RTT делят канал справедливее, чем при Reno.
- Fast convergence: если потеря случилась раньше, чем окно достигло
  прошлого W_max, значит, в канал пришли новые потоки, и CUBIC запоминает
  W_max ещё меньше, уступая им полосу.

Модуль регистрирует свою таблицу операций:

```c
// linux: net/ipv4/tcp_cubic.c
static struct tcp_congestion_ops cubictcp __read_mostly = {
	.init		= cubictcp_init,
	.ssthresh	= cubictcp_recalc_ssthresh,
	.cong_avoid	= cubictcp_cong_avoid,
	.set_state	= cubictcp_state,
	.undo_cwnd	= tcp_reno_undo_cwnd,
	.cwnd_event	= cubictcp_cwnd_event,
	.pkts_acked     = cubictcp_acked,
	.owner		= THIS_MODULE,
	.name		= "cubic",
};
```

Кроме кубического роста, CUBIC включает HyStart: во время slow start он
следит за ростом RTT и за промежутками между подтверждениями и выходит
из slow start, как только видит, что очередь в сети начала расти, —
раньше, чем случится потеря. При выходе `snd_ssthresh` становится равным
текущему cwnd.

BBR (Bottleneck Bandwidth and RTT) — алгоритм второго типа. Он не
считает потерю сигналом перегрузки. Вместо этого он непрерывно оценивает
две величины: максимальную скорость доставки (по подтверждениям) и
минимальный RTT, — и отправляет с темпом, равным оценке полосы, держа в
полёте около одного BDP. Это позволяет работать на каналах со случайными
потерями (беспроводных, дальних), где CUBIC принимал бы каждую потерю за
перегрузку.

Алгоритм выбирается для всей системы sysctl
`net.ipv4.tcp_congestion_control` и для отдельного сокета опцией
`TCP_CONGESTION`. Непривилегированный процесс может выбрать только
алгоритмы из `tcp_allowed_congestion_control`, и только уже
загруженные: загрузить модуль `tcp_bbr` по требованию может лишь процесс
с `CAP_NET_ADMIN`.

```text
$ cat /proc/sys/net/ipv4/tcp_available_congestion_control
reno cubic
$ cat /proc/sys/net/ipv4/tcp_congestion_control
cubic
```

Программа `tcpbulk` передаёт данные через loopback и печатает, что TCP
узнал о соединении к концу передачи:

```c
{{#include ../../examples/21-networking/tcpbulk.c:send}}
```

```text
$ examples/21-networking/build/tcpbulk 512
congestion control: cubic
sent 512 MiB in 0.131 s (32.9 Gbit/s)
snd_mss=65483 rtt=42us rttvar=1us rto=201ms
cwnd=24 ssthresh=20 segs_out=10445 retrans=0
sender: SO_SNDBUF=4194304
receiver: 536870912 bytes, SO_RCVBUF 131072 -> 1510968
$ examples/21-networking/build/tcpbulk 512 reno
congestion control: reno
sent 512 MiB in 0.113 s (38.0 Gbit/s)
snd_mss=65483 rtt=39us rttvar=3us rto=201ms
cwnd=48 ssthresh=2147483647 segs_out=11480 retrans=0
sender: SO_SNDBUF=4194304
receiver: 536870912 bytes, SO_RCVBUF 131072 -> 1342411
$ examples/21-networking/build/tcpbulk 16 bbr
TCP_CONGESTION: No such file or directory
```

- MSS на loopback — 65483. MTU устройства 65536, но поле длины в
  заголовке IP 16-битное, и маршрут ограничивает MTU значением
  `IP_MAX_MTU` = 65535; из них 20 байтов занимает заголовок IP, 20 —
  заголовок TCP и 12 — опция timestamps.
- RTT — около 40 микросекунд, а RTO — 201 мс: срабатывает нижняя граница
  `TCP_RTO_MIN` (200 мс) плюс округление до тика.
- Потерь нет (`retrans=0`). У CUBIC `ssthresh` конечен, хотя ни одной
  потери не было: из slow start соединение вывел HyStart, заметив рост
  RTT, и записал в `snd_ssthresh` тогдашний cwnd, 20. Дальше окно росло
  уже медленно, в режиме congestion avoidance, и дошло до 24. У Reno
  `ssthresh` остался бесконечным (`TCP_INFINITE_SSTHRESH`), то есть
  соединение формально всё ещё в slow start. И всё же окно у обоих
  остановилось на нескольких десятках сегментов (точные числа от запуска
  к запуску разные): дальше оно не растёт, потому что отправитель
  перестаёт упираться в cwnd — скорость ограничивает процессор,
  копирующий данные, — и `tcp_is_cwnd_limited()` запрещает рост.
- Буфер отправки упёрся в максимум `tcp_wmem[2]` = 4 МиБ, буфер приёма
  autotuning поднял со 131072 до 1,3–1,5 МБ.
- BBR не загружен, а загрузить его без `CAP_NET_ADMIN` нельзя — отсюда
  `ENOENT` из `setsockopt()`.

### Nagle, delayed ACK и закрытие

Два старых механизма экономят пакеты при обмене маленькими порциями.

Алгоритм Нейгла (Nagle): если в полёте есть неподтверждённые данные, а
новая порция меньше MSS, она не отправляется, а копится, пока не придёт
подтверждение или не наберётся полный сегмент. Это защищает сеть от
потока сегментов по одному байту (как при посимвольном вводе в
`telnet`). Проверку делает `tcp_nagle_test()` в цикле
`tcp_write_xmit()`, который мы видели. Опция `TCP_NODELAY` выключает
алгоритм: её ставят программы, для которых важна задержка каждой
маленькой порции (интерактивные протоколы, RPC). Противоположная опция
`TCP_CORK` задерживает частичные сегменты, пока программа не снимет
пробку, — для тех, кто формирует ответ несколькими вызовами `send()`.
Без опций Linux также применяет autocorking: если в qdisc или драйвере
уже есть данные этого сокета, маленькая порция подождёт их отправки и
уйдёт вместе со следующими.

Delayed ACK: получатель не подтверждает каждый сегмент сразу, а ждёт —
вдруг приложение ответит, и подтверждение поедет вместе с ответом, или
придёт второй сегмент, и одно подтверждение покроет оба. Linux
подтверждает сразу каждый второй полный сегмент, а в остальных случаях
ждёт таймер от `TCP_DELACK_MIN` (40 мс) до `TCP_DELACK_MAX` (200 мс).
В начале соединения и после паузы ядро включает режим quickack и
подтверждает немедленно, чтобы не тормозить slow start отправителя.
Сочетание Нейгла с delayed ACK — классическая ловушка: клиент отправляет
запрос двумя `send()`, второй кусок ждёт подтверждения первого
(Нейгл), а сервер ждёт 40 мс, прежде чем подтвердить первый кусок
(delayed ACK). Отсюда задержки по 40 мс в протоколах «запрос-ответ» без
`TCP_NODELAY`.

Закрытие соединения — обмен FIN в обе стороны. Сторона, первой
вызвавшая `close()` или `shutdown(SHUT_WR)`, отправляет FIN, проходит
`FIN_WAIT1` и `FIN_WAIT2` и, получив FIN собеседника, попадает в
`TIME_WAIT` на `TCP_TIMEWAIT_LEN` = 60 секунд. Это состояние нужно для
двух вещей: если последний ACK потеряется, собеседник повторит FIN, и
его нужно будет подтвердить снова; и запоздавшие сегменты старого
соединения не должны попасть в новое соединение с той же четвёркой
адресов и портов. Полный `tcp_sock` на 60 секунд держать незачем,
поэтому ядро заменяет его облегчённым `struct inet_timewait_sock`, тем
самым, что делит `sock_common` с полным сокетом, — и он лежит в `ehash`
на месте соединения. Увидеть его можно сразу после короткой передачи:

```text
$ examples/21-networking/build/tcpbulk 1 > /dev/null
$ ss -tano state time-wait
Recv-Q Send-Q Local Address:Port  Peer Address:Port
0      0          127.0.0.1:46644    127.0.0.1:60155 timer:(timewait,59sec,0)
```

В `TIME_WAIT` попала сторона отправителя `tcpbulk` (эфемерный порт
46644): она первой вызвала `shutdown(SHUT_WR)`. Таймер показывает
оставшееся время. Если `close()` вызван, когда в очереди приёма лежат
непрочитанные данные, ядро не проходит этот обмен, а сразу отправляет
RST и сбрасывает соединение: собеседник получит `ECONNRESET`.

## Netfilter

### Hooks в пути пакета

Netfilter — каркас внутри стека, позволяющий другим подсистемам
вмешиваться в путь пакета, не меняя код IP. Мы уже встретили его точки
вызова: `NF_HOOK(..., NF_INET_PRE_ROUTING, ...)` в `ip_rcv()`,
`NF_INET_LOCAL_IN` в `ip_local_deliver()`, `NF_INET_LOCAL_OUT` в
`__ip_local_out()`, `NF_INET_POST_ROUTING` в `ip_output()`. Пятая точка,
`NF_INET_FORWARD`, — в `ip_forward()`, для транзитных пакетов.

```c
// linux: include/uapi/linux/netfilter.h
enum nf_inet_hooks {
	NF_INET_PRE_ROUTING,
	NF_INET_LOCAL_IN,
	NF_INET_FORWARD,
	NF_INET_LOCAL_OUT,
	NF_INET_POST_ROUTING,
	NF_INET_NUMHOOKS,
	NF_INET_INGRESS = NF_INET_NUMHOOKS,
};
```

Расположение точек относительно маршрутизации определяет, что в каждой
из них можно сделать:

```text
  приём ─→ PRE_ROUTING ─→ [маршрут] ─→ LOCAL_IN ─→ сокет
                              │
                              └──────→ FORWARD ──┐
                                                 ↓
  сокет ─→ [маршрут] ─→ LOCAL_OUT ─→ [маршрут] ─→ POST_ROUTING ─→ передача
```

- `PRE_ROUTING` — до поиска маршрута. Только здесь можно изменить адрес
  назначения так, чтобы маршрут искался уже для нового адреса: это
  destination NAT (проброс портов). Здесь же conntrack начинает
  отслеживать входящие пакеты.
- `LOCAL_IN` — пакет точно адресован этой машине. Основное место для
  фильтрации входящего трафика (цепочка `input`).
- `FORWARD` — пакет пересылается дальше (машина работает
  маршрутизатором, `net.ipv4.ip_forward` = 1).
- `LOCAL_OUT` — пакет, созданный на этой машине, после первого поиска
  маршрута. Если правило здесь изменит адрес назначения или метку,
  маршрут будет найден заново (`ip_route_me_harder()`).
- `POST_ROUTING` — перед уходом в устройство, для всех исходящих.
  Source NAT и маскарадинг — здесь, потому что только здесь известен
  выходной интерфейс.

Кроме IPv4-точек, у netfilter есть точки для IPv6, ARP, моста и для
устройства: `NF_NETDEV_INGRESS` и `NF_NETDEV_EGRESS` (мы видели их в
`__netif_receive_skb_core()` и `__dev_queue_xmit()`) работают до IP, на
уровне кадров.

### `NF_HOOK` и `nf_hook_slow()`

Функция, которую подсистема вешает на точку, описывается структурой
`struct nf_hook_ops`:

```c
// linux: include/linux/netfilter.h
struct nf_hook_ops {
	struct list_head	list;
	struct rcu_head		rcu;

	/* User fills in from here down. */
	nf_hookfn		*hook;
	struct net_device	*dev;
	void			*priv;
	u8			pf;
	enum nf_hook_ops_type	hook_ops_type:8;
	unsigned int		hooknum;
	/* Hooks are ordered in ascending priority. */
	int			priority;
};
```

`pf` — семейство (`NFPROTO_IPV4`...), `hooknum` — точка, `priority` —
место в порядке вызова, `hook` — сама функция. Регистрация
(`nf_register_net_hook()`) выполняется для конкретного network
namespace: у каждого свой набор hooks. Ядро не хранит список `nf_hook_ops`
для вызова: при регистрации оно строит для точки компактный массив
`struct nf_hook_entries` — пары «функция, `priv`», отсортированные по
приоритету, — и публикует его через RCU. Вызов выглядит так:

```c
// linux: include/linux/netfilter.h
static inline int nf_hook(u_int8_t pf, unsigned int hook, struct net *net,
			  struct sock *sk, struct sk_buff *skb,
			  struct net_device *indev, struct net_device *outdev,
			  int (*okfn)(struct net *, struct sock *, struct sk_buff *))
{
	struct nf_hook_entries *hook_head = NULL;
	int ret = 1;

#ifdef CONFIG_JUMP_LABEL
	if (__builtin_constant_p(pf) &&
	    __builtin_constant_p(hook) &&
	    !static_key_false(&nf_hooks_needed[pf][hook]))
		return 1;
#endif

	rcu_read_lock();
	switch (pf) {
	case NFPROTO_IPV4:
		hook_head = rcu_dereference(net->nf.hooks_ipv4[hook]);
		break;
...
	if (hook_head) {
		struct nf_hook_state state;

		nf_hook_state_init(&state, hook, pf, indev, outdev,
				   sk, net, okfn);

		ret = nf_hook_slow(skb, &state, hook_head, 0);
	}
	rcu_read_unlock();

	return ret;
```

- Static key `nf_hooks_needed[pf][hook]`: если на эту точку никто не
  зарегистрирован ни в одном namespace, проверка превращается в
  безусловный переход, и netfilter не стоит ничего. На машине без
  межсетевого экрана и conntrack пакет проходит точки «бесплатно».
- Иначе из network namespace пакета берётся массив функций точки, и
  `nf_hook_slow()` вызывает их.
- Возврат 1 означает «все пропустили». Макрос `NF_HOOK()` в этом случае
  сам вызывает функцию продолжения `okfn` — `ip_rcv_finish()`,
  `ip_local_deliver_finish()`, `dst_output()`. Поэтому путь пакета в
  исходниках и выглядит как цепочка «`NF_HOOK` → функция `_finish`».

```c
// linux: net/netfilter/core.c
int nf_hook_slow(struct sk_buff *skb, struct nf_hook_state *state,
		 const struct nf_hook_entries *e, unsigned int s)
{
	unsigned int verdict;
	int ret;

	for (; s < e->num_hook_entries; s++) {
		verdict = nf_hook_entry_hookfn(&e->hooks[s], skb, state);
		switch (verdict & NF_VERDICT_MASK) {
		case NF_ACCEPT:
			break;
		case NF_DROP:
			kfree_skb_reason(skb,
					 SKB_DROP_REASON_NETFILTER_DROP);
			ret = NF_DROP_GETERR(verdict);
			if (ret == 0)
				ret = -EPERM;
			return ret;
		case NF_QUEUE:
			ret = nf_queue(skb, state, s, verdict);
			if (ret == 1)
				continue;
			return ret;
		case NF_STOLEN:
			return NF_DROP_GETERR(verdict);
		default:
			WARN_ON_ONCE(1);
			return 0;
		}
	}

	return 1;
}
```

Каждая функция возвращает вердикт:

- `NF_ACCEPT` — «я не возражаю», и вызывается следующая функция точки.
  Пакет проходит точку, только если все сказали `NF_ACCEPT`.
- `NF_DROP` — пакет освобождается с причиной
  `SKB_DROP_REASON_NETFILTER_DROP` (её видно в трассировке
  `skb:kfree_skb`), а вызывающий получает ошибку. Для локально
  отправленного пакета это `-EPERM`, и `send()` вернёт `EPERM`: правило
  `drop` в цепочке `output` даёт программе «Operation not permitted».
- `NF_QUEUE` — передать пакет в user space через netlink (nfqueue);
  программа вынесет вердикт, и обход продолжится со следующей функции.
- `NF_STOLEN` — функция забрала пакет себе (например, отложила для
  сборки фрагментов) и сама отвечает за его дальнейшую судьбу.

Порядок вызова задаёт приоритет. Для IPv4 стандартные значения
перечислены в `enum nf_ip_hook_priorities`:

```c
// linux: include/uapi/linux/netfilter_ipv4.h
enum nf_ip_hook_priorities {
	NF_IP_PRI_FIRST = __KERNEL_INT_MIN,
	NF_IP_PRI_RAW_BEFORE_DEFRAG = -450,
	NF_IP_PRI_CONNTRACK_DEFRAG = -400,
	NF_IP_PRI_RAW = -300,
	NF_IP_PRI_SELINUX_FIRST = -225,
	NF_IP_PRI_CONNTRACK = -200,
	NF_IP_PRI_MANGLE = -150,
	NF_IP_PRI_NAT_DST = -100,
	NF_IP_PRI_FILTER = 0,
	NF_IP_PRI_SECURITY = 50,
	NF_IP_PRI_NAT_SRC = 100,
	NF_IP_PRI_SELINUX_LAST = 225,
	NF_IP_PRI_CONNTRACK_HELPER = 300,
	NF_IP_PRI_CONNTRACK_CONFIRM = __KERNEL_INT_MAX,
	NF_IP_PRI_LAST = __KERNEL_INT_MAX,
};
```

Порядок осмыслен. Сначала сборка фрагментов (conntrack нужен целый
пакет), затем `raw` (здесь можно пометить пакет как неотслеживаемый),
затем conntrack, затем `mangle` (изменение полей), destination NAT,
фильтрация, source NAT и в самом конце — подтверждение записи conntrack.
Таблицы iptables повторяли эти уровни; в nftables приоритет цепочки
задаётся явно числом или этими именами (`filter`, `dstnat`, `srcnat`...).

### Conntrack

Межсетевой экран без памяти мог бы только смотреть на отдельные пакеты:
«TCP на порт 22 пропустить». Но правило «пропускать ответы на наши
исходящие соединения» требует знать, какие соединения существуют.
Conntrack (connection tracking, `net/netfilter/nf_conntrack_*.c`) — эта
память. Он регистрирует hooks в четырёх точках:

```c
// linux: net/netfilter/nf_conntrack_proto.c
static const struct nf_hook_ops ipv4_conntrack_ops[] = {
	{
		.hook		= ipv4_conntrack_in,
		.pf		= NFPROTO_IPV4,
		.hooknum	= NF_INET_PRE_ROUTING,
		.priority	= NF_IP_PRI_CONNTRACK,
	},
	{
		.hook		= ipv4_conntrack_local,
		.pf		= NFPROTO_IPV4,
		.hooknum	= NF_INET_LOCAL_OUT,
		.priority	= NF_IP_PRI_CONNTRACK,
	},
	{
		.hook		= nf_confirm,
		.pf		= NFPROTO_IPV4,
		.hooknum	= NF_INET_POST_ROUTING,
		.priority	= NF_IP_PRI_CONNTRACK_CONFIRM,
	},
	{
		.hook		= nf_confirm,
		.pf		= NFPROTO_IPV4,
		.hooknum	= NF_INET_LOCAL_IN,
		.priority	= NF_IP_PRI_CONNTRACK_CONFIRM,
	},
};
```

На входе в стек (`PRE_ROUTING` для пришедших, `LOCAL_OUT` для созданных
здесь) `nf_conntrack_in()` извлекает из пакета кортеж (tuple): адреса,
протокол, порты (для ICMP — тип, код и идентификатор). По кортежу он
ищет запись `struct nf_conn` в хеш-таблице. У записи два кортежа: для
направления оригинала и для направления ответа (адреса и порты
переставлены), и оба вставлены в хеш-таблицу, поэтому и пакет запроса, и
пакет ответа находят одну и ту же запись. Если запись не найдена,
создаётся новая, но пока не вставляется в таблицу: пакет ещё может быть
отброшен правилами. Вставка — «подтверждение» — делается функцией
`nf_confirm()` на выходе из стека, с наименьшим приоритетом: в
`POST_ROUTING` или `LOCAL_IN`, когда пакет прошёл всё.

Найденная или созданная запись прикрепляется к skb (поле `_nfct`)
вместе с информацией о том, чем этот пакет является для соединения:

```c
// linux: include/uapi/linux/netfilter/nf_conntrack_common.h
enum ip_conntrack_info {
	/* Part of an established connection (either direction). */
	IP_CT_ESTABLISHED,

	/* Like NEW, but related to an existing connection, or ICMP error
	   (in either direction). */
	IP_CT_RELATED,

	/* Started a new connection to track (only
           IP_CT_DIR_ORIGINAL); may be a retransmission. */
	IP_CT_NEW,

	/* >= this indicates reply direction */
	IP_CT_IS_REPLY,
```

Из этого строятся состояния, которые видят правила: `new` — первый
пакет соединения, `established` — соединение, в котором уже были
пакеты в обе стороны, `related` — пакет, связанный с известным
соединением (ICMP-ошибка о нём или соединение данных FTP), `invalid` —
пакет, который conntrack не смог отнести ни к чему осмысленному. Для TCP
conntrack дополнительно ведёт собственную машину состояний
(`SYN_SENT`, `ESTABLISHED`, `FIN_WAIT`, `TIME_WAIT`...) и проверяет, что
номера последовательности лежат в окне, — поэтому может отбросить
поддельный RST. У каждой записи таймаут: для установленного TCP — 5
суток без пакетов, для UDP — 30–120 секунд.

Записи можно посмотреть утилитой `conntrack` (пакет `conntrack`):

```text
# conntrack -L -p tcp --dport 8080
tcp      6 431999 ESTABLISHED src=127.0.0.1 dst=127.0.0.1 sport=51234 dport=8080 src=127.0.0.1 dst=127.0.0.1 sport=8080 dport=51234 [ASSURED] mark=0 use=1
conntrack v1.4.8 (conntrack-tools): 1 flow entries have been shown.
```

В строке — протокол, оставшийся таймаут в секундах, состояние TCP по
мнению conntrack, кортеж оригинала, кортеж ответа и флаг `ASSURED`
(соединение видело трафик в обе стороны и не будет вытеснено первым при
переполнении таблицы). Размер таблицы ограничен sysctl
`net.netfilter.nf_conntrack_max`; при переполнении новые соединения
отбрасываются с сообщением `nf_conntrack: table full, dropping packet` в
журнале ядра — частая причина загадочных потерь на нагруженных
серверах.

### NAT

NAT (Network Address Translation) построен поверх conntrack, и в этом
его главная идея: правило NAT применяется только к первому пакету
соединения. Когда первый пакет проходит цепочку `nat` и правило
`dnat to 192.0.2.10` или `masquerade`, NAT изменяет у записи conntrack
кортеж ответа так, как будет выглядеть ответ после подмены, — и
запоминает отображение. Все последующие пакеты соединения, в обе стороны,
переписываются функцией `nf_nat_packet()` по этому отображению, без
обращения к правилам. Поэтому изменение правил NAT не действует на уже
установленные соединения, а цепочки типа `nat` видят только пакеты в
состоянии `new`.

Hooks NAT стоят на приоритетах `NF_IP_PRI_NAT_DST` (−100) в
`PRE_ROUTING` и `LOCAL_OUT` — destination NAT до маршрутизации, — и
`NF_IP_PRI_NAT_SRC` (100) в `POST_ROUTING` и `LOCAL_IN` — source NAT
после. Подмена адреса требует пересчёта контрольных сумм IP и TCP/UDP,
и NAT делает это инкрементально, по разнице старого и нового значения, а
не по всему пакету.

### Свой hook: модуль `nfcount`

Чтобы увидеть, насколько прост интерфейс netfilter, напишем модуль,
который вешает функцию на `LOCAL_IN` сразу после фильтрующих таблиц,
считает входящие IPv4-пакеты по протоколам и, если задан параметр
`drop_port`, отбрасывает UDP-датаграммы на этот порт.

```c
{{#include ../../examples/21-networking/nfcount.c:hook}}
```

- Функция получает skb и `struct nf_hook_state` с точкой, устройствами
  и namespace. В `LOCAL_IN` IP-заголовок уже проверен `ip_rcv_core()`, и
  `skb->data` всё ещё указывает на него (IP-заголовок снимается позже, в
  `ip_local_deliver_finish()`), поэтому `ip_hdr(skb)` безопасен.
- UDP-заголовок может лежать во фрагментах skb, поэтому перед чтением
  `pskb_may_pull()` гарантирует, что он в линейной части. Эта функция
  может перераспределить буфер, поэтому после неё указатель на
  IP-заголовок перечитывается.
- Вердикт `NF_DROP` — и `nf_hook_slow()` освободит skb; `NF_ACCEPT` —
  и пакет пойдёт дальше, к сокету.
- `priority = NF_IP_PRI_FILTER + 1` ставит нас после цепочек nftables с
  приоритетом `filter`: пакеты, отброшенные межсетевым экраном, мы не
  увидим.
- В `nfcount_init()` hook регистрируется вызовом
  `nf_register_net_hook(&init_net, &nfcount_ops)` — только в начальном
  network namespace. Пакеты контейнеров со своим network namespace
  модуль не увидит. Модуль, которому нужны все namespace, регистрирует
  `struct pernet_operations` через `register_pernet_subsys()`: её метод
  `init` вызывается для каждого существующего и каждого нового
  namespace, а `exit` — при удалении namespace. Так устроена, например,
  таблица `filter` старого iptables (`iptable_filter_net_ops` в
  `net/ipv4/netfilter/iptable_filter.c`): её `init` регистрирует таблицу
  и hooks в очередном namespace.

Соберём модуль, загрузим его с `drop_port=9999`, пошлём на этот порт
датаграмму (через псевдофайл bash `/dev/udp`), а затем сделаем один
HTTP-запрос к локальному серверу:

```text
$ make -C examples/21-networking modules
# insmod examples/21-networking/nfcount.ko drop_port=9999
# cat /proc/nfcount
tcp 0
udp 0
icmp 0
other 0
dropped 0
$ python3 -m http.server 8000 --bind 127.0.0.1 >/dev/null 2>&1 &
$ echo hello > /dev/udp/127.0.0.1/9999
$ curl -s -o /dev/null http://127.0.0.1:8000/
# cat /proc/nfcount
tcp 12
udp 1
icmp 0
other 0
dropped 1
# echo 0 > /sys/module/nfcount/parameters/drop_port
# rmmod nfcount
```

Датаграмма на порт 9999 была засчитана и отброшена: до сокета она не
дошла бы, даже если бы на порту кто-то слушал. Один HTTP-запрос дал 12
TCP-сегментов в `LOCAL_IN`: через loopback проходят пакеты обеих сторон,
поэтому мы видим и сегменты клиента, и сегменты сервера — рукопожатие,
запрос, ответ, подтверждения и обмен FIN. То же число показывает и
счётчик `TcpInSegs` в `nstat`, если сделать запрос без модуля на машине,
где нет другого TCP-трафика (`nstat -n`, запрос, `nstat TcpInSegs`). Параметр
`drop_port` создан с правами `0644`, и его можно менять на ходу через
sysfs (см. главу 20).

## nftables

### От iptables к nftables

Двадцать лет межсетевым экраном Linux был iptables: модуль `x_tables`
с таблицами `filter`, `nat`, `mangle`, `raw`, жёстко привязанными к
hooks, и отдельными реализациями для IPv4, IPv6, ARP и моста
(`iptables`, `ip6tables`, `arptables`, `ebtables`). Правило iptables —
структура с фиксированными полями (адреса, интерфейсы) и цепочкой
«matches» и «target», каждый из которых — отдельный модуль ядра со своим
кодом разбора. У этой схемы были системные недостатки. Набор правил
загружался и заменялся целиком: чтобы добавить одно правило, `iptables`
читал всю таблицу из ядра, добавлял правило в user space и записывал
всю таблицу обратно, — на десятках тысяч правил это секунды. Правила
проверялись линейно, одно за другим. Каждая новая возможность требовала
нового модуля ядра и новой версии утилиты.

nftables (с ядра 3.13, `net/netfilter/nf_tables_*.c`) устроен иначе.

- **Виртуальная машина.** Ядро не знает, что такое «адрес назначения» или
  «порт». Оно умеет выполнять маленькие инструкции — выражения
  (expressions): загрузить байты из заголовка пакета в регистр, сравнить
  регистр с константой, найти значение в наборе, выдать вердикт. Правило
  — это программа из выражений, которую составляет утилита `nft`. Новый
  синтаксис правил чаще всего не требует изменений ядра.
- **Одна подсистема для всех семейств.** Семейства `ip`, `ip6`, `inet`
  (IPv4 и IPv6 вместе), `arp`, `bridge`, `netdev` обслуживаются одним
  кодом.
- **Транзакции через netlink.** Изменения передаются сообщениями
  netlink пачкой и применяются атомарно: либо вся пачка, либо ничего.
  Добавление одного правила не трогает остальные.
- **Наборы и словари.** Множества адресов, портов, интервалов и
  отображения «ключ → вердикт» хранятся в ядре в хеш-таблицах и деревьях,
  и одно правило с поиском в наборе заменяет тысячи линейных правил.

Утилита `iptables` в современных дистрибутивах (`iptables-nft`) —
обёртка, которая переводит старый синтаксис в правила nftables; старые
модули matches при необходимости выполняются через выражение
`nft_compat`.

### Таблицы, цепочки, правила

Объекты nftables вложены друг в друга. Таблица (table) — контейнер
семейства без собственной семантики; её имя выбирает пользователь.
Цепочка (chain) — список правил. Базовая цепочка (base chain) привязана к
hook netfilter: при её создании указываются тип (`filter`, `nat`,
`route`), hook, приоритет и политика по умолчанию, и nftables
регистрирует `nf_hook_ops`, функция которой выполняет цепочку. Обычные
цепочки ни к чему не привязаны и вызываются переходами `jump` и `goto`
из других цепочек. Правило (rule) — последовательность выражений.

Создадим таблицу, которая на этой машине разрешает входящие пакеты
установленных соединений, SSH и loopback, считает и отбрасывает попытки
подключиться на порт 8080, а остальное отбрасывает политикой:

```text
# nft add table inet demo
# nft add chain inet demo input '{ type filter hook input priority filter; policy drop; }'
# nft add rule inet demo input ct state established,related accept
# nft add rule inet demo input iif lo tcp dport 8080 counter drop
# nft add rule inet demo input iif lo accept
# nft add rule inet demo input tcp dport 22 accept
# nft list table inet demo
table inet demo {
	chain input {
		type filter hook input priority filter; policy drop;
		ct state established,related accept
		iif "lo" tcp dport 8080 counter packets 0 bytes 0 drop
		iif "lo" accept
		tcp dport 22 accept
	}
}
```

Цепочка `input` с типом `filter` в семействе `inet` превращается в два
`nf_hook_ops` — для `NFPROTO_IPV4` и `NFPROTO_IPV6` в точке
`NF_INET_LOCAL_IN` с приоритетом 0 (`filter`). Функция hook — обёртка
`nft_do_chain_inet()`, вызывающая `nft_do_chain()` с цепочкой в
качестве `priv`. Правило `ct state established,related accept` стоит
первым не случайно: подавляющее большинство пакетов относится к
установленным соединениям, и после этой проверки им не нужно проходить
остальные правила.

Проверим правило с портом 8080 из user space. Отброшенный SYN приводит к
тому, что клиент ждёт повторов:

```text
$ curl -m 2.5 http://127.0.0.1:8080/
curl: (28) Connection timed out after 2502 milliseconds
# nft list chain inet demo input | grep 8080
		iif "lo" tcp dport 8080 counter packets 3 bytes 180 drop
# nft delete table inet demo
```

За две с половиной секунды клиент отправил SYN три раза — исходный и
два повтора с интервалом в секунду (линейные таймауты SYN), — и все три
попали в счётчик: по 60 байтов, 20 байтов заголовка IP и 40 байтов
заголовка TCP с опциями SYN.
Удаление таблицы удаляет вместе с ней цепочки, правила и регистрацию
hooks.

### Виртуальная машина: `nft_do_chain()`

Посмотрим, во что превращается правило. Опция `--debug=netlink`
показывает выражения, которые `nft` отправляет в ядро:

```text
# nft --debug=netlink add rule inet demo input iif lo tcp dport 8080 counter drop
inet demo input
  [ meta load iif => reg 1 ]
  [ cmp eq reg 1 0x00000001 ]
  [ meta load l4proto => reg 1 ]
  [ cmp eq reg 1 0x00000006 ]
  [ payload load 2b @ transport header + 2 => reg 1 ]
  [ cmp eq reg 1 0x0000901f ]
  [ counter pkts 0 bytes 0 ]
  [ immediate reg 0 drop ]
```

Это программа для регистровой машины. `meta load iif` загружает в
регистр 1 индекс входного интерфейса, `cmp eq` сравнивает его с 1
(индекс `lo`); если не равно, правило прекращается. Затем загружается
номер протокола транспортного уровня и сравнивается с 6 (TCP). `payload
load 2b @ transport header + 2` загружает два байта со смещением 2 от
начала заголовка TCP — порт назначения — и сравнивает с 8080 в сетевом
порядке байтов (`0x1f90`, выведенное как число в порядке процессора).
`counter` увеличивает счётчик правила, `immediate reg 0 drop` пишет в
регистр 0 — регистр вердикта — значение `drop`. Утилита знает формат
заголовка TCP; ядро знает только «загрузить 2 байта со смещением 2».

Интерпретатор этих программ — `nft_do_chain()`:

```c
// linux: net/netfilter/nf_tables_core.c
do_chain:
	if (genbit)
		blob = rcu_dereference(chain->blob_gen_1);
	else
		blob = rcu_dereference(chain->blob_gen_0);

	rule = (struct nft_rule_dp *)blob->data;
next_rule:
	regs.verdict.code = NFT_CONTINUE;
	for (; !rule->is_last ; rule = nft_rule_next(rule)) {
		nft_rule_dp_for_each_expr(expr, last, rule) {
			if (expr->ops == &nft_cmp_fast_ops)
				nft_cmp_fast_eval(expr, &regs);
			else if (expr->ops == &nft_cmp16_fast_ops)
				nft_cmp16_fast_eval(expr, &regs);
			else if (expr->ops == &nft_bitwise_fast_ops)
				nft_bitwise_fast_eval(expr, &regs);
			else if (expr->ops != &nft_payload_fast_ops ||
				 !nft_payload_fast_eval(expr, &regs, pkt))
				expr_call_ops_eval(expr, &regs, pkt);

			if (regs.verdict.code != NFT_CONTINUE)
				break;
		}

		switch (regs.verdict.code) {
		case NFT_BREAK:
			regs.verdict.code = NFT_CONTINUE;
			nft_trace_copy_nftrace(pkt, &info);
			continue;
		case NFT_CONTINUE:
			nft_trace_packet(pkt, &regs.verdict,  &info, rule,
					 NFT_TRACETYPE_RULE);
			continue;
		}
		break;
	}
```

- **Два поколения правил.** У цепочки два «блоба» с правилами,
  `blob_gen_0` и `blob_gen_1`, а `genbit` — текущее поколение
  namespace. Транзакция строит новый блоб для следующего поколения, пока
  пакеты бегут по старому, а фиксация транзакции переключает
  `gencursor` одной записью. Так достигается атомарность: пакет видит
  либо весь старый набор правил, либо весь новый, — и без блокировок на
  пути пакета, под защитой RCU.
- **Регистры.** `struct nft_regs` — массив из 20 32-битных регистров на
  стеке; первый из них — регистр вердикта. В начале каждого правила
  вердикт — `NFT_CONTINUE`.
- **Выражения.** Цикл по выражениям правила вызывает для каждого его
  `eval`. Самые частые — сравнение, побитовые операции, загрузка из
  заголовка — вызываются напрямую, без косвенного вызова: это та же
  борьба с ценой косвенных вызовов, что и `INDIRECT_CALL`.
- **Несовпадение.** Выражение, условие которого не выполнено (например,
  `cmp eq` с другим значением), записывает в регистр вердикта
  `NFT_BREAK`: правило прерывается, вердикт сбрасывается на
  `NFT_CONTINUE`, и выполнение идёт к следующему правилу.
- **Вердикт.** Если правило выставило `accept`, `drop` или другой
  окончательный вердикт, цикл прерывается.

Окончание функции обрабатывает переходы и политику:

```c
// linux: net/netfilter/nf_tables_core.c
	switch (regs.verdict.code & NF_VERDICT_MASK) {
	case NF_ACCEPT:
	case NF_QUEUE:
	case NF_STOLEN:
		return regs.verdict.code;
	case NF_DROP:
		return NF_DROP_REASON(pkt->skb, SKB_DROP_REASON_NETFILTER_DROP, EPERM);
	}

	switch (regs.verdict.code) {
	case NFT_JUMP:
		if (WARN_ON_ONCE(stackptr >= NFT_JUMP_STACK_SIZE))
			return NF_DROP;
		jumpstack[stackptr].rule = nft_rule_next(rule);
		stackptr++;
		fallthrough;
	case NFT_GOTO:
		chain = regs.verdict.chain;
		goto do_chain;
	case NFT_CONTINUE:
	case NFT_RETURN:
		break;
	default:
		WARN_ON_ONCE(1);
	}

	if (stackptr > 0) {
		stackptr--;
		rule = jumpstack[stackptr].rule;
		goto next_rule;
	}
...
	if (nft_base_chain(basechain)->policy == NF_DROP)
		return NF_DROP_REASON(pkt->skb, SKB_DROP_REASON_NETFILTER_DROP, EPERM);

	return nft_base_chain(basechain)->policy;
```

- Окончательные вердикты netfilter (`accept`, `drop`, `queue`) сразу
  возвращаются в `nf_hook_slow()`. Важно, что `accept` завершает
  только эту цепочку и этот hook — другие функции точки и другие базовые
  цепочки с большим приоритетом всё равно будут вызваны, а `drop`
  окончателен для пакета.
- `jump` запоминает следующее правило в стеке возвратов (глубина до
  `NFT_JUMP_STACK_SIZE` = 16) и переходит в другую цепочку; `goto`
  переходит без возврата. Когда правила вызванной цепочки кончились или
  встретился `return`, выполнение продолжается с сохранённого правила.
- Если правила базовой цепочки кончились без вердикта, применяется её
  политика (`policy drop` в нашем примере).

### Наборы и словари вердиктов

Линейный проход по правилам стоит пропорционально их числу. nftables
предлагает вместо сотни правил «если адрес равен X — drop» одно правило
с поиском в наборе:

```text
# nft add set inet demo blocked '{ type ipv4_addr; flags interval; }'
# nft add element inet demo blocked '{ 192.0.2.0/24, 198.51.100.7 }'
# nft add rule inet demo input ip saddr @blocked drop
# nft add map inet demo ports '{ type inet_service : verdict; }'
# nft add element inet demo ports '{ 22 : accept, 8080 : drop }'
# nft add rule inet demo input tcp dport vmap @ports
```

Выражение `lookup` ищет значение регистра в наборе, и для этого ядро
выбирает структуру данных по свойствам набора: хеш-таблицу для точных
значений (`nft_set_hash`), дерево или специальную структуру для
интервалов (`nft_set_rbtree`, `nft_set_pipapo` для составных
интервалов). Словарь вердиктов (verdict map, `vmap`) возвращает сразу
вердикт: одно правило с `vmap` заменяет таблицу «порт → действие»
любого размера за время одного поиска. Наборы можно менять из user space
(добавлять и удалять элементы) без перезагрузки правил, и даже из самих
правил — выражением `dynset`, например, добавляя в набор адреса,
превысившие лимит подключений.

## Итоги

Сетевой стек решает задачи, которых не решает сетевая карта:
мультиплексирует пакеты между тысячами сокетов, делает из ненадёжной
доставки IP надёжный упорядоченный поток TCP, ограничивает скорость
отправителя окнами и распределяет память и полосу между программами.
Он живёт в ядре, потому что пакет может отдать нужному сокету только тот,
кто видит все сокеты, и потому что соединение TCP со своими таймерами
живёт дольше вызовов процесса и даже самого процесса. Протоколы
устроены уровнями, каждый дописывает свой заголовок при передаче и
снимает при приёме, и представление пакета в ядре построено так, чтобы
это не требовало копирования.

Сокет — это два объекта. `struct socket` связан с файлом sockfs (inode
`S_IFSOCK`, `file->private_data`) и с таблицей `proto_ops` семейства
(`inet_stream_ops`), а `struct sock` — сетевая сущность с очередями
`sk_receive_queue`, `sk_write_queue` и `sk_backlog`, пределами
`sk_rcvbuf` и `sk_sndbuf`, учётом памяти `sk_rmem_alloc`,
`sk_wmem_alloc`, `sk_wmem_queued` и составной блокировкой `sk_lock`
(spinlock плюс флаг владения процессом). `struct sock` может жить без
файла: соединение до `accept()` и после `close()`. `socket(2)` выбирает
семейство по `net_families[]` (с подгрузкой модуля `net-pf-N`), а
`inet_create()` — протокол по `inetsw[]`: пара `proto_ops`/`struct
proto` (`inet_stream_ops`/`tcp_prot`) задаёт двухуровневую диспетчеризацию
`sock_sendmsg()` → `inet_sendmsg()` → `tcp_sendmsg()`. Структуры
вкладываются первым полем: `tcp_sock` ⊃ `inet_connection_sock` ⊃
`inet_sock` ⊃ `sock`, а `sk_alloc()` сразу выделяет полный объект из
slab-кэша протокола. Входящий сегмент находит сокет в `inet_hashinfo`:
сначала точное совпадение четвёрки в `ehash` (там же запросы на
соединение и TIME_WAIT), потом слушающие сокеты в `lhash2`; `bhash`
служит `bind()` и `connect()`.

Пакет — `struct sk_buff`, описатель над буфером: `head`, `data`, `tail`,
`end` (у `tail` и `end` смещения), смещения заголовков уровней, `cb[48]`
для личных данных уровня, `len` и `data_len`. `skb_reserve()`,
`skb_put()`, `skb_push()`, `skb_pull()` только двигают указатели. За
`end` лежит `skb_shared_info` с массивом фрагментов-страниц (до 17),
`frag_list`, параметрами GSO и счётчиком `dataref`, который позволяет
клонам делить данные; клонированные данные менять нельзя без
`skb_unclone()`. `truesize` — полная цена пакета в памяти, именно она
сравнивается с `sk_rcvbuf`: однобайтовая датаграмма стоит 960 байтов
(объект `skb_small_head_cache` на 704 байта плюс 256 на описатель), и
буфер UDP в 212992 байта вмещает 221 такую датаграмму. Поэтому ядро
удваивает значение `SO_RCVBUF`.

Устройство — `struct net_device` с `net_device_ops` (`ndo_open`,
`ndo_stop`, `ndo_start_xmit`) и массивами очередей приёма и передачи.
Драйвер и карта обмениваются кадрами через кольца дескрипторов в памяти:
при приёме карта пишет кадры по DMA в заранее выданные буферы и ставит
бит готовности, при передаче драйвер заполняет дескрипторы и пишет хвост
кольца в регистр. Многоочередные карты распределяют потоки по кольцам и
процессорам хешем RSS. Loopback превращает передачу в приём через
`__netif_rx()` и проходит весь стек, кроме драйвера.

Приём: прерывание только переводит очередь в режим опроса —
`napi_schedule()` ставит `napi_struct` в per-CPU `poll_list` и поднимает
`NET_RX`. `net_rx_action()` вызывает `poll` драйвера с весом 64 при
общем бюджете 300 пакетов и 2 мс (`time_squeeze` в
`/proc/net/softnet_stat` считает выходы по бюджету); драйвер, сделавший
меньше веса, завершает опрос `napi_complete_done()` и включает
прерывания. Современные драйверы берут буферы приёма из page_pool,
который возвращает страницы освобождённых skb в кольцо вместе с готовым
отображением DMA, а программа XDP может отбросить, отразить или
перенаправить кадр прямо в драйвере, до выделения skb. Пакеты идут
через GRO, склеивающий сегменты потока в большие
skb, пачками в `__netif_receive_skb_core()`: taps (`AF_PACKET`,
`tcpdump`), ingress `tc` и netfilter, `rx_handler`, обработчик протокола
из `ptype_base` (`ip_rcv()`). RPS и loopback используют per-CPU очередь
`input_pkt_queue` (до 1000 пакетов) и NAPI-контекст `backlog`. IP
проверяет заголовок, проходит `PRE_ROUTING`, находит маршрут (early
demux по сокету или FIB, таблицы `local` и `main`), и `dst_entry->input`
решает судьбу пакета: `ip_local_deliver()` собирает фрагменты, проходит
`LOCAL_IN` и вызывает `tcp_v4_rcv()` по `inet_protos[]`. TCP находит
сокет и под spinlock либо обрабатывает сегмент сразу, либо, если
сокетом владеет процесс, кладёт в `sk_backlog`, который процесс разберёт
в `release_sock()`. Данные ложатся в `sk_receive_queue`, и
`sock_def_readable()` будит ожидающих по очереди ожидания сокета.

Передача: `tcp_sendmsg_locked()` копирует данные в страничные фрагменты
skb очереди отправки (до `size_goal` ≈ 64 КиБ), ждёт при `sk_wmem_queued`
≥ `sk_sndbuf`; `tcp_write_xmit()` для каждого skb проверяет pacing,
cwnd, окно получателя, Нейгла и TSQ и вызывает `tcp_transmit_skb()`,
который отправляет клон, оставляя оригинал в `tcp_rtx_queue`. IP пишет
заголовок, проходит `LOCAL_OUT` и `POST_ROUTING`, подсистема соседей
дописывает заголовок канального уровня из `hh_cache` или откладывает
пакет до ответа ARP. `__dev_queue_xmit()` выбирает очередь передачи; в
7.0 отправители сначала кладут skb в lock-free `defer_list` qdisc, и
блокировку берёт только первый. Qdisc (`pfifo_fast` в ядре, `fq_codel` в
Ubuntu) упорядочивает и прореживает очередь перед кольцом, выталкивание
ограничено 64 кадрами, остаток досылает `NET_TX`. BQL ограничивает байты
в кольце драйвера, TSQ — байты сокета ниже TCP. GSO и TSO режут большие
пакеты на сегменты в самом конце. Завершение передачи освобождает клон,
деструктор уменьшает `sk_wmem_alloc` и разрешает TSQ следующую порцию.

TCP: состояния из `tcp_states.h`, включая `TCP_NEW_SYN_RECV` для
облегчённых запросов. SYN создаёт `request_sock` в `ehash`, ACK —
полный сокет в accept queue; обе очереди ограничены `backlog` из
`listen()` (не больше `somaxconn`), и проверка строгая, поэтому в accept
queue помещается `backlog + 1` соединение; лишние SYN отбрасываются
(`ListenOverflows`), а при переполнении SYN queue включаются SYN cookies.
Активная сторона повторяет SYN первые пять раз через секунду
(`tcp_syn_linear_timeouts` = 4 линейных таймаута после начального),
потом с удвоением. Байты нумеруются, подтверждения кумулятивны, RTO = SRTT +
4·RTTVAR по Джейкобсону, но не меньше 200 мс; потери обнаруживаются в
основном по SACK и RACK, TLP страхует хвост. Отправитель ограничен
окном получателя (`snd_una + snd_wnd`, масштаб `wscale` выбирается по
наибольшему из `tcp_rmem[2]` и `rmem_max`, окно не сужается) и окном
перегрузки cwnd (начальное 10 сегментов, slow start до `ssthresh`, затем рост по алгоритму). Буферы
подстраиваются: `tcp_sndbuf_expand()` даёт два окна сегментов
наихудшего размера, DRS увеличивает `sk_rcvbuf` по темпу чтения;
явный `SO_RCVBUF`/`SO_SNDBUF` выключает подстройку. Алгоритмы congestion
control сменные через `tcp_congestion_ops`: CUBIC (умолчание, β = 0,7,
кубический рост к W_max, HyStart), Reno, BBR с моделью канала и
`cong_control`.

Netfilter — пять точек IPv4 (`PRE_ROUTING`, `LOCAL_IN`, `FORWARD`,
`LOCAL_OUT`, `POST_ROUTING`) плюс точки устройства. Функции
регистрируются в network namespace через `nf_hook_ops` с приоритетом,
вызываются `nf_hook_slow()` по порядку и возвращают `NF_ACCEPT`,
`NF_DROP` (отправителю `EPERM`), `NF_QUEUE`, `NF_STOLEN`; без
зарегистрированных функций static key делает точку бесплатной.
Conntrack отслеживает соединения по кортежам в обе стороны, подтверждая
запись в последней точке, и даёт правилам состояния `new`,
`established`, `related`, `invalid`; NAT меняет запись conntrack на
первом пакете, а остальные переписываются по ней. nftables — регистровая
виртуальная машина: правило из выражений (`meta`, `payload`, `cmp`,
`lookup`, `counter`, `immediate`), атомарные транзакции через два
поколения правил, переходы `jump`/`goto` со стеком в 16 уровней,
политика базовой цепочки, наборы и словари вердиктов вместо линейных
списков правил.

## Вопросы для самопроверки

1. Почему у сокета два объекта, `struct socket` и `struct sock`? Приведите
   две ситуации, в которых `struct sock` существует без файла.
2. Что произойдёт при `socket(AF_INET, SOCK_STREAM, 0)` — какие таблицы
   просмотрит ядро, чтобы выбрать `tcp_prot`, и почему `sk_alloc()`
   выделяет сразу `tcp_sock`?
3. Почему пакет из softirq не обрабатывается сразу, если сокетом владеет
   процесс, и кто в итоге обработает отложенный сегмент?
4. Зачем `skb_reserve()` вызывают до записи данных? Что случится, если
   при передаче headroom окажется меньше суммы заголовков?
5. Почему ядро удваивает значение `SO_RCVBUF`? Сколько однобайтовых
   UDP-датаграмм поместится в очередь при `SO_RCVBUF` = 100000 и почему?
6. Что делает обработчик прерывания NAPI-драйвера и почему он не
   обрабатывает пакеты сам? Что произойдёт, если драйвер включит
   прерывания до `napi_complete_done()`?
7. На каком процессоре обрабатывается TCP-сегмент, пришедший через
   loopback, и на каком — пришедший через многоочередную карту с RSS?
8. Почему `tcpdump` видит входящие пакеты, которые потом отбросит
   nftables, но не видит отброшенные XDP?
9. Как IP понимает, что пакет адресован этой машине? При чём здесь
   таблица маршрутизации `local`?
10. Сервер вызвал `listen(fd, 3)` и не вызывает `accept()`. Сколько
    клиентов установят соединение, что будет с остальными и через
    сколько они повторят попытку?
11. Почему RTO на loopback равен 200 мс, хотя RTT — десятки
    микросекунд? Что было бы при RTO, равном нескольким RTT?
12. Чем окно получателя отличается от окна перегрузки? Какое из них
    ограничивало отправку в программе `tcpwin`, а какое — в `tcpbulk`?
13. Почему окно перегрузки не растёт, если приложение пишет данные
    медленнее, чем позволяет cwnd?
14. Зачем нужны BQL и TSQ, если уже есть `fq_codel`?
15. Почему правило NAT, добавленное во время работы, не влияет на уже
    установленные соединения?
16. Какой вердикт получит `send()` для пакета, отброшенного цепочкой
    `output`, и откуда берётся этот код ошибки?
17. Как nftables добивается того, что пакет видит либо старый, либо
    новый набор правил целиком, не беря блокировок на пути пакета?

## Лабораторные работы

Работы 1–3 выполняются без прав root. Для работ 4 и 5 нужны права root
(загрузка модулей, трассировка, nftables); их удобно выполнять в
виртуальной машине. Примеры собираются командой
`make -C examples/21-networking all`.

### Лабораторная работа 1. Сокет от file descriptor до хеш-таблицы

**Цель.** Проследить связь между file descriptor процесса, inode sockfs,
записью в хеш-таблицах TCP и тем, что показывают `ss` и `/proc/net/tcp`;
увидеть сокет в состоянии TIME_WAIT, у которого уже нет файла.

**Шаги.**

1. Запустите программу `sockfd` и сопоставьте её вывод с разделом
   «Сокеты в ядре»: номер inode в `/proc/self/fd`, тип `S_IFSOCK`,
   выбранный протокол, удвоенный `SO_RCVBUF`, строку `/proc/net/tcp`.
2. Запустите простой сервер и найдите его слушающий сокет тремя путями:
   по ссылке в `/proc/<pid>/fd`, через `ss -e` и в `/proc/net/tcp`
   (порт 8000 — это `1F40` в шестнадцатеричной записи):

   ```text
   $ python3 -m http.server 8000 --bind 127.0.0.1 >/dev/null 2>&1 &
   $ P=$!
   $ readlink /proc/$P/fd/3
   $ ss -Htlne 'sport = :8000'
   $ awk '$2 ~ /:1F40$/ {print $2, $3, $4, $10}' /proc/net/tcp
   ```

3. Сделайте один запрос и снова посмотрите в `/proc/net/tcp`:

   ```text
   $ curl -s -o /dev/null http://127.0.0.1:8000/
   $ awk '$2 ~ /:1F40$/ || $3 ~ /:1F40$/ {print $2, $3, $4, $10}' /proc/net/tcp
   $ kill $P
   ```

**Ожидаемый результат.**

```text
$ readlink /proc/$P/fd/3
socket:[1556444]
$ ss -Htlne 'sport = :8000'
LISTEN 0      5      127.0.0.1:8000 0.0.0.0:* uid:1000 ino:1556444 sk:1009 cgroup:/ <->
$ awk '$2 ~ /:1F40$/ {print $2, $3, $4, $10}' /proc/net/tcp
0100007F:1F40 00000000:0000 0A 1556444
$ curl -s -o /dev/null http://127.0.0.1:8000/
$ awk '$2 ~ /:1F40$/ || $3 ~ /:1F40$/ {print $2, $3, $4, $10}' /proc/net/tcp
0100007F:1F40 00000000:0000 0A 1556444
0100007F:1F40 0100007F:9D96 06 0
```

Номер inode одинаков во всех трёх источниках: это `i_ino` из
`sock_alloc()`. `ss` для слушающего сокета показывает в `Send-Q`
максимум accept queue — 5, столько передаёт в `listen()` модуль
`http.server`. После запроса появилась вторая строка: соединение со
стороны сервера в состоянии `06` — `TCP_TIME_WAIT`. Сервер HTTP/1.0
закрыл соединение первым, поэтому в TIME_WAIT оказался он. Номер inode
у этой записи 0: TIME_WAIT — облегчённый `inet_timewait_sock` в `ehash`,
у него нет ни `struct socket`, ни файла.

**Задания со звёздочкой.**

- Найдите в `/proc/<pid>/fdinfo/3` поля файла сокета и объясните, откуда
  берётся значение `flags`. Как изменится вывод, если сокет создан с
  `SOCK_NONBLOCK`?
- Напишите программу, которая создаёт 10 000 сокетов TCP без `bind()`,
  и сравните, как меняется строка `sockets: used` в `/proc/net/sockstat`
  и объём slab-кэша `TCP` в `/proc/slabinfo` (если он доступен).
- Выясните по исходникам `ss` или ядра (`net/ipv4/inet_diag.c`), как
  `ss` получает список сокетов, не читая `/proc/net/tcp`.

### Лабораторная работа 2. Очереди `listen()` и потерянные SYN

**Цель.** Убедиться, что рукопожатие TCP выполняет ядро без участия
приложения, измерить ёмкость accept queue и увидеть отброшенные SYN и
их повторы.

**Шаги.**

1. Запустите `backlog` с разными параметрами: размер backlog, число
   клиентов и время ожидания в миллисекундах. Перед каждым запуском
   сбрасывайте счётчики `nstat -n`, после — смотрите `nstat | grep -i listen`.

   ```text
   $ cd examples/21-networking
   $ nstat -n; build/backlog 0 4; nstat | grep -i listen
   $ build/backlog 3 6 1500 | tail -2
   $ build/backlog 100000 2
   ```

2. Найдите в `tcp_conn_request()` проверку, которая отбросила SYN, и в
   `__sys_listen_socket()` — ограничение `backlog`.

**Ожидаемый результат.**

```text
$ nstat -n; build/backlog 0 4; nstat | grep -i listen
listen(fd, 0): accept queue 1 of max 0
client 0: ESTABLISHED retransmits=0
client 1: SYN_SENT    retransmits=0
client 2: SYN_SENT    retransmits=0
client 3: SYN_SENT    retransmits=0
TcpExtListenOverflows           3                  0.0
TcpExtListenDrops               3                  0.0
$ build/backlog 3 6 1500 | tail -2
client 4: SYN_SENT    retransmits=1
client 5: SYN_SENT    retransmits=1
$ build/backlog 100000 2
listen(fd, 100000): accept queue 2 of max 4096
client 0: ESTABLISHED retransmits=0
client 1: ESTABLISHED retransmits=0
```

Даже при `backlog` = 0 одно соединение устанавливается: условие
переполнения `sk_ack_backlog > sk_max_ack_backlog` строгое. Три
отброшенных SYN дали три `ListenOverflows`. Через 1,5 секунды каждый
ожидающий клиент один раз повторил SYN. `backlog` больше `somaxconn`
молча урезается до 4096.

**Задания со звёздочкой.**

- Измените `backlog.c` так, чтобы после замера сервер вызвал `accept()`
  для всех соединений, и измерьте, через сколько миллисекунд клиенты из
  `SYN_SENT` переходят в `ESTABLISHED`. Объясните результат через
  `tcp_syn_linear_timeouts`.
- Пусть клиенты после установления соединения отправляют по 100 байтов.
  Проверьте через `SIOCINQ` на принятом позже сокете, что данные пришли
  до вызова `accept()`.
- Прочитайте в `tcp_conn_request()` ветку `want_cookie` и в
  `net/ipv4/syncookies.c` функцию `cookie_v4_check()`. Какие опции TCP
  теряются при установлении соединения через SYN cookie и почему?

### Лабораторная работа 3. Окна, буферы и память сокета

**Цель.** Увидеть flow control в действии: нулевое окно, данные,
скопившиеся в очередях обеих сторон, учёт памяти `truesize` и то, как
`ss` показывает внутреннее состояние TCP.

**Шаги.**

1. Запустите `truesize` и объясните каждую строку таблицы через
   размеры объектов slab: 704 байта `skb_small_head_cache`, блоки
   kmalloc, 256 байтов описателя.
2. Запустите `tcpwin` с паузой и, пока получатель не читает, посмотрите
   на оба сокета через `ss` (опция `-m` — память сокета, `-i` — внутренние
   параметры TCP):

   ```text
   $ build/tcpwin 3 > /dev/null &
   $ sleep 1
   $ ss -Htmi state established dst 127.0.0.1 | fold -s -w 76
   ```

**Ожидаемый результат.**

```text
$ ss -Htmi state established dst 127.0.0.1 | fold -s -w 76
0      2496512 127.0.0.1:36738 127.0.0.1:47229
	 skmem:(r0,rb131072,t0,tb2626560,f1280,w2546432,o0,bl0,d0) cubic
wscale:10,10 rto:205 backoff:2 rtt:4.51/8.965 mss:47616 pmtu:65535
rcvmss:536 advmss:65483 cwnd:10 bytes_sent:176128 bytes_retrans:47616
bytes_acked:128513 segs_out:10 segs_in:5 data_segs_out:6 send 845Mbps
lastsnd:955 lastrcv:1208 lastack:747 pacing_rate 1.69Gbps delivery_rate
9.52Gbps delivered:7 busy:1208ms rwnd_limited:1208ms(100.0%) retrans:0/1
dsack_dups:1 rcv_space:65495 rcv_ssthresh:65495 notsent:2496512
minrtt:0.027 rcv_wnd:65536
128512 0       127.0.0.1:47229 127.0.0.1:36738
	 skmem:(r132352,rb131072,t0,tb2626560,f2816,w0,o0,bl0,d3) cubic
wscale:10,10 rto:200 rtt:0.021/0.01 ato:80 mss:32768 pmtu:65535
rcvmss:47616 advmss:65483 cwnd:10 bytes_received:128512 segs_out:4
segs_in:10 data_segs_in:6 send 125Gbps lastsnd:1209 lastrcv:956 lastack:956
pacing_rate 250Gbps delivered:1 app_limited rcv_rtt:0.037 rcv_space:65483
rcv_ssthresh:94328 minrtt:0.021 snd_wnd:65536
```

Первая запись — отправитель. `Send-Q` и `notsent` — 2496512 байтов,
не отправленных ни разу: они ждут окна. `skmem` расшифровывается полями
`struct sock`: `w` — `sk_wmem_queued`, `tb` — `sk_sndbuf`. Отправка
полностью ограничена окном получателя (`rwnd_limited` 100%), `backoff:2`
— таймер зондов нулевого окна удваивался дважды. Один сегмент был
отправлен повторно (`bytes_retrans:47616`) и оказался дубликатом
(`dsack_dups:1`): получатель сообщил через D-SACK, что уже имел эти
данные.

Вторая запись — получатель. `Recv-Q` — 128512 непрочитанных байтов,
`r` — `sk_rmem_alloc` = 132352 байта `truesize`, что уже больше `rb` =
`sk_rcvbuf` = 131072, а `d3` — `sk_drops`: три сегмента получатель
отбросил, потому что буфер был полон. Именно на них отправитель
ответил повтором после таймаута.

**Задания со звёздочкой.**

- Добавьте в `tcpwin.c` вызов `setsockopt(SO_RCVBUF)` для получателя
  до `listen()` и проверьте, что autotuning перестал увеличивать буфер
  после чтения. Почему опцию нужно ставить на слушающий сокет, а не на
  принятый?
- Повторите `tcpbulk` с размерами 1, 16 и 512 МиБ и объясните, почему
  итоговый `SO_RCVBUF` получателя зависит от объёма передачи.
- Измените `truesize.c` так, чтобы получатель задавал `SO_RCVBUF`, и
  найдите наименьшее значение, при котором в очередь помещается одна
  датаграмма на 16000 байтов. Сравните с правилом в
  `__udp_enqueue_schedule_skb()`.

### Лабораторная работа 4. Путь пакета в трассировке

**Цель.** Увидеть путь одной датаграммы через loopback по точкам
трассировки стека: постановку в очередь устройства, приём через backlog
процессора, опрос NAPI и освобождение пакета с причиной.

**Шаги.**

1. Запишите события сетевых точек трассировки, пока bash отправляет
   одну UDP-датаграмму на порт, где никто не слушает:

   ```text
   # trace-cmd record -e net:net_dev_queue -e net:netif_rx \
       -e net:netif_receive_skb -e napi:napi_poll -e skb:kfree_skb \
       bash -c 'echo hi > /dev/udp/127.0.0.1/9'
   # trace-cmd report
   ```

2. Сопоставьте каждое событие с функцией из раздела «Путь пакета на
   приём» и с местом, где стоит точка трассировки (`grep -rn
   trace_net_dev_queue net/core/dev.c`).

**Ожидаемый результат.**

```text
# trace-cmd report
cpus=6
            bash-5120  [002] ..b1.  8731.402215: net_dev_queue:        dev=lo skbaddr=0xffff8d4ac2e1b600 len=45 net_cookie=1
            bash-5120  [002] ..b1.  8731.402219: netif_rx:             dev=lo skbaddr=0xffff8d4ac2e1b600 len=31 net_cookie=1
            bash-5120  [002] ..s1.  8731.402224: netif_receive_skb:    dev=lo skbaddr=0xffff8d4ac2e1b600 len=31 net_cookie=1
            bash-5120  [002] ..s1.  8731.402229: net_dev_queue:        dev=lo skbaddr=0xffff8d4ac2e1c900 len=73 net_cookie=1
            bash-5120  [002] ..s1.  8731.402231: netif_rx:             dev=lo skbaddr=0xffff8d4ac2e1c900 len=59 net_cookie=1
            bash-5120  [002] ..s1.  8731.402234: kfree_skb:            skbaddr=0xffff8d4ac2e1b600 rx_sk=(nil) protocol=2048 location=__udp4_lib_rcv+0x6b5/0xb80 reason: NO_SOCKET
            bash-5120  [002] ..s1.  8731.402240: netif_receive_skb:    dev=lo skbaddr=0xffff8d4ac2e1c900 len=59 net_cookie=1
            bash-5120  [002] ..s1.  8731.402246: napi_poll:            napi poll on napi struct 0xffff8d50bfaa2e50 for device (no_device) work 2 budget 64
```

Все события — на одном процессоре и в контексте процесса `bash`: пакет
loopback обрабатывается синхронно. `net_dev_queue` фиксирует кадр длиной
45 байтов (14 Ethernet + 20 IP + 8 UDP + 3 байта данных) на входе в
`__dev_queue_xmit()`; флаг `b` в колонке контекста — softirq запрещены
(`rcu_read_lock_bh()`). `netif_rx` — постановка в `input_pkt_queue`
после того, как `eth_type_trans()` снял 14 байтов. Затем, при включении
softirq, выполняется `NET_RX` (флаг `s`) — и `netif_receive_skb`. UDP не
нашёл сокет на порту 9 и сначала отправил ICMP-ответ «port unreachable»
(73 байта: заголовки плюс копия исходного IP-пакета) — он прошёл
`net_dev_queue` и `netif_rx` уже внутри softirq, — а затем освободил
исходный skb с причиной `NO_SOCKET`. Тот же вызов `process_backlog()`
забрал из очереди и ICMP-пакет. Последнее
событие — итог опроса NAPI-контекста backlog (у него нет устройства):
обработано 2 пакета при весе 64.

**Задания со звёздочкой.**

- Повторите запись с `tcpbulk 64` и посчитайте события `napi_poll`, у
  которых `work` равно `budget`. Что это говорит о режиме работы NAPI?
- Добавьте событие `tcp:tcp_probe` и постройте по нему график `snd_cwnd`
  во времени для передачи через loopback.
- Отправьте датаграмму на порт, где слушает сокет с маленьким
  `SO_RCVBUF`, переполните его и найдите в трассировке причину
  освобождения skb. Какой счётчик в `nstat` растёт одновременно?

### Лабораторная работа 5. Свой netfilter hook и nftables

**Цель.** Зарегистрировать функцию в точке netfilter, увидеть её
вердикты на настоящем трафике и сравнить с цепочкой nftables в той же
точке.

**Шаги.**

1. Соберите и загрузите модуль `nfcount` с параметром `drop_port`,
   отправьте датаграмму на этот порт и сделайте HTTP-запрос к
   локальному серверу, как в разделе «Свой hook: модуль `nfcount`».
   Затем выгрузите модуль.
2. Создайте таблицу nftables с цепочкой `input` и правилом, которое
   отбрасывает TCP на порт 8080 со счётчиком, и посмотрите на
   байт-код правила:

   ```text
   # nft add table inet lab
   # nft add chain inet lab input '{ type filter hook input priority filter; }'
   # nft --debug=netlink add rule inet lab input tcp dport 8080 counter drop
   $ curl -m 2.5 http://127.0.0.1:8080/
   # nft list chain inet lab input
   ```

3. Отправьте датаграмму в отброшенный порт UDP из программы и
   посмотрите, какую ошибку вернёт `send()`, если отбросить пакет в
   цепочке `output`:

   ```text
   # nft add chain inet lab output '{ type filter hook output priority filter; }'
   # nft add rule inet lab output udp dport 9999 drop
   $ echo hi > /dev/udp/127.0.0.1/9999
   # nft delete table inet lab
   ```

**Ожидаемый результат.**

```text
# nft --debug=netlink add rule inet lab input tcp dport 8080 counter drop
inet lab input
  [ meta load l4proto => reg 1 ]
  [ cmp eq reg 1 0x00000006 ]
  [ payload load 2b @ transport header + 2 => reg 1 ]
  [ cmp eq reg 1 0x0000901f ]
  [ counter pkts 0 bytes 0 ]
  [ immediate reg 0 drop ]
$ curl -m 2.5 http://127.0.0.1:8080/
curl: (28) Connection timed out after 2502 milliseconds
# nft list chain inet lab input
table inet lab {
	chain input {
		type filter hook input priority filter; policy accept;
		tcp dport 8080 counter packets 3 bytes 180 drop
	}
}
...
$ echo hi > /dev/udp/127.0.0.1/9999
bash: echo: write error: Operation not permitted
```

Правило — шесть выражений регистровой машины. Три SYN за 2,5 секунды
отброшены в `LOCAL_IN`, и клиент не получил ни ответа, ни отказа — для
него это «тишина в сети». В цепочке `output` вердикт `NF_DROP` вернулся
из `nf_hook_slow()` как `-EPERM` по цепочке вызовов до `send()`, и
программа сразу узнала об отказе. Модуль `nfcount` с приоритетом
`NF_IP_PRI_FILTER + 1` при этом не увидел бы отброшенных SYN: цепочка с
приоритетом `filter` (0) выполняется раньше.

**Задания со звёздочкой.**

- Добавьте в `nfcount` второй `nf_hook_ops` на `NF_INET_LOCAL_OUT` и
  выведите в `/proc/nfcount` счётчики исходящих пакетов. Сравните
  входящие и исходящие для одного HTTP-запроса через loopback.
- Замените правило с портом 8080 на набор портов и словарь вердиктов
  (`vmap`) и проверьте командой `nft --debug=netlink`, какое выражение
  выполняет поиск.
- Включите трассировку правил `nft add rule inet lab input meta nftrace
  set 1` и прочитайте её командой `nft monitor trace`. Найдите в
  `nft_do_chain()` вызовы, которые порождают эти сообщения.
