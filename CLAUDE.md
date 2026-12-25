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
  `todo`, `writing`, `reviewing`, `done`, `blocked`.
- `.superpowers/sdd/2026-12-25-linux-book/progress.md` — журнал
  subagent-driven-разработки (в git не попадает). По главам он вторичен:
  при расхождении прав `PROGRESS.md`.
- `STYLE.md` — правила книги (для агентов; оркестратору достаточно знать,
  что он есть). `prompts/writer.md`, `prompts/reviewer.md` — шаблоны
  заданий агентам.
- Спецификация: `docs/superpowers/specs/2026-12-25-linux-book-design.md`,
  план: `docs/superpowers/plans/2026-12-25-linux-book.md` (для работы
  над главами не нужны — всё нужное есть здесь).

## Алгоритм при старте и после каждой главы

1. Прочитать `PROGRESS.md`.
2. Если фаза `pilot` и глава 03 в статусе `done` — **остановиться**:
   показать заказчику путь к главе (`src/part-1-foundation/03-syscalls.md`),
   к PDF (`build/linux-inside.pdf`), цифры из `PROGRESS.md`, спросить про
   тон, глубину, плотность и оформление, и **ждать ответа**. Правки
   заказчика вносятся в `STYLE.md`, `prompts/*.md` и главу 03. После
   явного «ок» — фазу в `PROGRESS.md` сменить на `autonomous`, закоммитить
   (`git commit -m "..." -- PROGRESS.md STYLE.md prompts` и что ещё
   правилось) и продолжить с шага 3. Перезапускать сессию не нужно.
3. Взять первую главу в порядке
   `03, 00, 01, 02, 04, 05, 06, …, 25`, у которой статус не `done`
   и не `blocked`. Если таких нет — все главы готовы: выполнить финальную
   проверку (раздел «Финал»).
4. Выполнить для неё цикл главы (ниже), затем вернуться к шагу 1.

## Цикл главы NN

Обозначения из «Карты глав» ниже: `FILE = src/<часть>/NN-<slug>.md`,
`EXAMPLES_DIR = examples/NN-<slug>`, `TITLE` — заголовок, `TOPICS` — темы.

1. **Подготовка (статус `writing`).**
   - В `src/SUMMARY.md` заменить draft-ссылку `- [TITLE]()` на
     `- [TITLE](<часть>/NN-<slug>.md)` (без нового коммита). Это нужно
     сразу: `scripts/check.sh NN` ищет главу в `SUMMARY.md`, а mdBook
     не создаёт отсутствующие файлы (`create-missing = false`).
   - Если `FILE` нет — создать его с одной строкой `# N. TITLE` (N — номер
     без ведущего нуля), чтобы сайт собирался. Создать `EXAMPLES_DIR`.
   - В `PROGRESS.md` поставить главе `writing`.
2. **Автор.** Агент `general-purpose` с промптом из `prompts/writer.md`,
   плейсхолдеры подставлены:
   - `{{NN}}`, `{{TITLE}}`, `{{FILE}}`, `{{EXAMPLES_DIR}}` — из карты;
   - `{{TOPICS}}` — темы главы из карты списком (плюс особые указания,
     если они есть для этой главы);
   - `{{PREV_CHAPTERS}}` — пути файлов всех глав в статусе `done` через
     пробел (или `нет`);
   - `{{MODE}}` — `resume`, если в `FILE` уже есть хотя бы один раздел
     (`grep -q '^## ' FILE`), иначе `new`.
3. **Проверка автора:** `scripts/check.sh NN` (смотреть только хвост
   вывода и итог `check: OK` / `check: FAILED`) и
   `python3 scripts/chapter_stats.py FILE`.
   - Если провал из-за того, что глава не дописана (автор сообщил, что
     остановился, или `words` ниже минимума) — новый агент-автор
     с `MODE=resume`. Так можно повторять, пока каждый запуск заметно
     прибавляет текст, но не больше 4 запусков автора на главу.
   - Если провал другой (цитата, пример, сборка) — вернуть автору через
     SendMessage вывод ошибки (если агент ещё доступен; иначе новый
     агент-автор с `MODE=resume` и текстом ошибки в начале промпта).
     Не больше 2 таких возвратов.
   - Если лимиты исчерпаны и проверка всё ещё падает — статус `blocked`,
     в «Заметки» — причина одной строкой; в `SUMMARY.md` вернуть
     draft-ссылку `- [TITLE]()`; закоммитить только `PROGRESS.md` и
     `src/SUMMARY.md` (файлы главы остаются в рабочем дереве для
     последующей доработки); перейти к следующей главе.
4. **Рецензент (статус `reviewing`).** Поставить `reviewing` в
   `PROGRESS.md`. Агент `general-purpose` с промптом из
   `prompts/reviewer.md` (те же плейсхолдеры; `{{MODE}}` — `new`, или
   `resume`, если рецензент для этой главы уже запускался и был прерван —
   то есть глава уже была в статусе `reviewing` при старте сессии).
5. **Проверка рецензента:** `scripts/check.sh NN` → `check: OK`,
   `python3 scripts/chapter_stats.py --require FILE` → exit 0. Если
   падает — до 2 возвратов рецензенту (SendMessage или новый рецензент
   с `MODE=resume`), иначе `blocked` как в шаге 3.
6. **Завершение.**
   - `make -C EXAMPLES_DIR clean`; убедиться, что
     `git status --short -- EXAMPLES_DIR` показывает только исходники
     (никаких бинарников и артефактов сборки).
   - В `PROGRESS.md`: статус `done`, «Слов» и «Лаб» — из
     `python3 scripts/chapter_stats.py FILE`. Колонка «Коммит» для этой
     главы заполняется при следующем изменении `PROGRESS.md` значением
     `git log -1 --format=%h -- FILE` (хеш коммита, в котором файл сам
     обновляется, заранее неизвестен).
   - Коммит **только по путям**:

     ```bash
     git add -- FILE EXAMPLES_DIR src/SUMMARY.md PROGRESS.md
     git commit -m "Глава NN: TITLE

     Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>" -- FILE EXAMPLES_DIR src/SUMMARY.md PROGRESS.md
     ```

     Если агент дописал `pdf/dictionary.txt` — добавить и его в оба списка
     путей.
   - В журнал SDD (`.superpowers/.../progress.md`) — одна строка
     «Глава NN: done, <hash>».

## Возобновление после остановки

- Глава в статусе `writing`: файл может быть оборван на полуслове. Не
  начинать заново и не пропускать: пройти цикл с шага 1 (подготовка
  идемпотентна), автор получит `MODE=resume`.
- Глава в статусе `reviewing`: пройти цикл с шага 4, рецензент получит
  `MODE=resume`.
- Если в рабочем дереве остались незакоммиченные изменения уже `done`-главы
  (сессия упала между обновлением `PROGRESS.md` и коммитом) — прогнать
  `scripts/check.sh NN` и закоммитить по шагу 6.
- Перед продолжением полезно `git status --short` и `git log --oneline -5`,
  чтобы увидеть, что успело закоммититься.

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

1. `scripts/check.sh` (все главы) → `check: OK`.
2. `grep -c ']()' src/SUMMARY.md` → `0` (если нет `blocked`).
3. Сводка по `build/spelling-*.txt`: явные опечатки исправить, термины
   добавить в `pdf/dictionary.txt`.
4. Агент-рецензент на связность всей книги: читает «Общую картину» и
   «Итоги» всех глав, ищет противоречия, повторы, битые «см. главу N»,
   правит.
5. `PROGRESS.md` — итоговая статистика: слова по главам, страницы PDF
   (строка `Output written on … (N pages)` в `build/book.log`). Коммит
   по путям.
6. Отчёт заказчику: что готово, что `blocked` и почему, как пушить и
   включить GitHub Pages (см. `README.md`).

## Команды

- `scripts/check.sh NN` — цитаты ядра, `make all`/`make test` примеров
  главы, объём (`--require`), сайт, PDF, орфография
  (`build/spelling-NN.txt`, только предупреждение). Итог — последняя
  строка `check: OK` / `check: FAILED`.
- `python3 scripts/chapter_stats.py [--require] FILE` →
  `words=N labs=M overview=yes|no`; `--require`: глава 00 — от 4000 слов,
  остальные — от 10000 слов, от 3 лабораторных, есть «Общая картина».
- `python3 scripts/verify_kernel_quotes.py FILE...` — сверка цитат ядра.
- `scripts/build-site.sh` → `book/`; `scripts/build-pdf.sh` →
  `build/linux-inside.pdf`.

## Карта глав

Порядок работы: **03, 00, 01, 02, 04, 05, …, 25.**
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

Части в `SUMMARY.md`: «Часть I. Фундамент» (00–04), «Часть II. Процессы»
(05–08), «Часть III. Память» (09–11), «Часть IV. Синхронизация и IPC»
(12–13), «Часть V. Файлы и ввод-вывод» (14–17), «Часть VI. Ядро и железо»
(18–21), «Часть VII. Изоляция и наблюдаемость» (22–24), «Часть VIII.
Программы в системе» (25).

### Темы глав (`{{TOPICS}}`)

Это минимум; автор расширяет его тем, что важно для понимания и для 7.0.

- **00 Предисловие.** Без «Общей картины», минимум 4000 слов. Как читать
  книгу (от общего к частному, «Общая картина» в начале каждой главы,
  лабораторные); как подготовить окружение (список пакетов apt из
  `README.md`, `scripts/setup.sh`, что он кладёт в `.cache/`); как ходить
  по исходникам ядра (`ctags`, `cscope`, `grep -rn`, структура дерева
  исходников); версия ядра 7.0 и почему цитаты именно из неё; соглашения
  книги (термины на английском, маркер `// linux:`, приглашения `$`/`#`).
- **01 Архитектура Linux.** Ядро и пространство пользователя, кольца
  защиты, монолит и модули; подсистемы ядра и как они связаны; границы
  user space / kernel space; что такое system call, interrupt, exception
  на уровне общей схемы.
- **02 Загрузка системы.** UEFI → загрузчик → ядро → initramfs → systemd;
  ранняя инициализация ядра (`start_kernel`), командная строка ядра,
  первый процесс.
- **03 Системные вызовы.** Путь от glibc до `entry_SYSCALL_64`, ABI
  регистров x86-64, инструкция `syscall`, MSR_LSTAR, `do_syscall_64`,
  `sys_call_table` и `SYSCALL_DEFINE`, возврат и errno, `syscall(2)` вручную
  и через inline asm, vDSO (`clock_gettime`), `strace` и `ptrace`,
  стоимость системного вызова, seccomp как фильтр на этом пути (кратко,
  со ссылкой на главу 22).
- **04 Компоновка и библиотеки.** ELF, секции и символы, статические
  и динамические библиотеки, PLT/GOT, `ld.so`, релокации, `LD_PRELOAD`,
  версии символов.
- **05 Процессы.** `task_struct`, fork/clone/exec, COW, загрузка ELF,
  завершение, зомби, wait.
- **06 Потоки.** NPTL, флаги clone, TLS, futex.
- **07 Планировщик.** EEVDF (и история CFS), классы планирования, RT, nice,
  переключение контекста.
- **08 Сигналы.** Генерация и доставка, маски, обработчики, sigframe,
  sigreturn, real-time сигналы, signalfd.
- **09 Виртуальная память.** Таблицы страниц, MMU, TLB, `mm_struct`, VMA,
  page fault.
- **10 Аллокаторы памяти.** buddy, SLUB, kmalloc/vmalloc, malloc в glibc,
  brk/mmap.
- **11 Page cache, swap и reclaim.** Page cache, swap, вытеснение (reclaim),
  OOM killer, huge pages.
- **12 Синхронизация в ядре.** Атомики, спинлоки, мьютексы, RCU, барьеры
  памяти.
- **13 Межпроцессное взаимодействие.** pipe, UNIX-сокеты, разделяемая
  память, семафоры, eventfd.
- **14 VFS.** inode, dentry, file, file descriptor.
- **15 Файловые системы.** ext4, журнал, procfs/sysfs, tmpfs, FUSE.
- **16 Модели ввода-вывода.** select/poll/epoll, io_uring.
- **17 Блочный уровень.** bio, blk-mq, планировщики I/O.
- **18 Прерывания и отложенная работа.** Аппаратные прерывания, softirq,
  tasklet, workqueue.
- **19 Время и таймеры.** jiffies, hrtimer, timerfd, clocksource.
- **20 Модули и драйверы.** Модуль hello, символьное устройство с
  `read`/`write`/`ioctl`, `/proc`- и `/sys`-интерфейсы, модель устройств.
  Все модули собираются через kbuild в `make all` (не загружаются).
- **21 Сетевой стек.** `sk_buff`, путь пакета, TCP изнутри, netfilter.
- **22 Права, capabilities, LSM, seccomp.**
- **23 Namespaces и cgroups v2.** Контейнер своими руками.
- **24 Трассировка и наблюдаемость.** ftrace, perf, kprobes, eBPF/bpftrace.
- **25 Пакеты и пакетные менеджеры.** Форматы deb/rpm/apk, сборка пакетов,
  устройство dpkg/apt/rpm/apk внутри (базы, maintainer scripts,
  разрешение зависимостей, подписи). Реально собрать `.deb`
  (`dpkg-deb --build` и `dpkg-buildpackage`) и `.rpm` (`rpmbuild`);
  разобрать `.apk` через `.cache/tools/apk.static`. Разобрать
  `ar`/`cpio`/`tar` внутри пакетов, `/var/lib/dpkg`, rpmdb, решатель
  зависимостей apt.
