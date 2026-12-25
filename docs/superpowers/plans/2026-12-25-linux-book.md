# Книга «Linux изнутри» — план реализации

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Собрать в репозитории большую учебную книгу по устройству Linux на русском языке: сайт (mdBook → GitHub Pages) и PDF (pandoc → XeLaTeX). Работа должна идти автономно и возобновляться после любой остановки.

**Architecture:** Главы — Markdown в `src/`, порядок задаёт только `src/SUMMARY.md`. Полные исходники примеров лежат в `examples/NN-*/` и включаются в главы через `{{#include}}`. Для PDF скрипт сам разворачивает include, Lua-фильтр приводит текст к виду для pandoc. Главная сессия только оркестрирует: на каждую главу запускает агента-автора, потом агента-рецензента. Состояние работы хранится в `PROGRESS.md`, инструкция по возобновлению — в `CLAUDE.md`.

**Tech Stack:** mdBook 0.4.52, pandoc 3.7 + XeLaTeX (TeX Live 2025), шрифты DejaVu Serif/Sans и JetBrains Mono, Python 3 (stdlib only — нет PyYAML), hunspell ru_RU, gcc, kbuild из `/lib/modules/$(uname -r)/build`, исходники `/usr/src/linux-source-7.0.0.tar.bz2`.

**Spec:** `docs/superpowers/specs/2026-12-25-linux-book-design.md`

## Global Constraints

- Повествование на русском. Технические термины всегда на английском (page fault, scheduler, page cache), без русских калек. При первом появлении термин объясняется по-русски.
- Комментарии в коде всегда на английском.
- Читатель знает C и консоль: синтаксис C и базовый shell не объяснять. Вся практика — через консольные команды.
- Каждая глава, начиная с главы 1, открывается разделом «Общая картина».
- Теория полная и техническая, не упрощённая, но разжёванная.
- Минимум ~10 000 слов текста на главу (без кода), максимума нет.
- Не менее 3 лабораторных работ на главу.
- Цитаты ядра — только из `linux-source-7.0.0`, с путём файла, сверенные с исходниками.
- В тексте нет пометок «не проверено». Root-зависимые лабораторные пишутся в базовом надёжном варианте.
- Никакого push. Коммиты только по путям: `git commit -- <paths>`. В индексе лежат файлы заказчика (`*.sh`, `claudecode.dockerfile`), их не трогать.
- Приложений нет.
- Порядок глав: сначала пробная глава 3, затем остановка и проверка заказчиком, затем 0, 1, 2, 4, 5, … 25.

## Review Focus

1. **Выдуманные цитаты ядра.** Агент «по памяти» цитирует функцию, которой нет в 7.0 или которая выглядит иначе. Ожидается, что сборка упадёт. Решение: `scripts/verify_kernel_quotes.py` в Task 1, тест на заведомо ложной цитате.
2. **Символы, которых нет в шрифте PDF.** Box-drawing в ASCII-схемах, стрелки, эмодзи. XeLaTeX молча пропускает такие глифы. Ожидается, что сборка упадёт с понятным сообщением. Решение: `build-pdf.sh` ищет в логе «Missing character», тест в Task 1.
3. **Длинные строки кода в PDF.** Строка не должна вылезать за поля: нужен перенос (`fvextra`, `breaklines`). Тест-фикстура со строкой 150 символов в Task 1.
4. **Ссылки между главами и `{{#include}}` в PDF.** На сайте `.md`-ссылки работают, а в PDF такая ссылка не должна стать битой внешней ссылкой, и include не должен остаться сырым текстом. Решение: Lua-фильтр и разворачивание include, тест в Task 1.
5. **Остановка на середине главы.** После остановки файл главы может остаться недописанным. При возобновлении глава в статусе `writing`/`reviewing` должна быть доведена до конца, а не начата заново и не пропущена. Решение: процедура в `CLAUDE.md` и `prompts/writer.md` (режим «доработать существующий файл»), Task 2.

---

## Карта глав

Номер (NN) и слаг задают имя файла `src/<part>/NN-<slug>.md` и каталог примеров `examples/NN-<slug>/`.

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

Названия частей: «Часть I. Фундамент», «Часть II. Процессы», «Часть III. Память», «Часть IV. Синхронизация и IPC», «Часть V. Файлы и ввод-вывод», «Часть VI. Ядро и железо», «Часть VII. Изоляция и наблюдаемость», «Часть VIII. Программы в системе». Темы каждой главы — список из спецификации. Это минимум, автор расширяет его.

---

### Task 1: Каркас книги и конвейер сборки

**Files:**
- Modify: `.gitignore` (заменить Jekyll-содержимое на `book/`, `build/`, `.cache/`, `examples/**/build/`, `*.o`, `*.ko`, `*.mod*`, `.*.cmd`, `Module.symvers`, `modules.order`)
- Modify: `README.md`
- Create: `book.toml`, `src/SUMMARY.md`
- Create: `scripts/setup.sh`, `scripts/build-site.sh`, `scripts/build-pdf.sh`, `scripts/build_pdf.py`, `scripts/verify_kernel_quotes.py`, `scripts/chapter_stats.py`, `scripts/check.sh`
- Create: `pdf/metadata.yaml`, `pdf/header.tex`, `pdf/filter.lua`
- Create: `.github/workflows/book.yml`
- Test: `tests/fixtures/` (тестовые главы), `tests/run.sh`

**Interfaces:**
- Produces:
  - `scripts/setup.sh`: идемпотентен. Распаковывает `/usr/src/linux-source-7.0.0.tar.bz2` в `.cache/linux-source-7.0.0/`, строит там `ctags -R` и `cscope -bqk`, скачивает `apk.static` из пакета `apk-tools-static` (dl-cdn.alpinelinux.org, latest-stable/main/x86_64) в `.cache/tools/apk.static`.
  - `scripts/build-site.sh`: `mdbook build` → `book/`.
  - `scripts/build-pdf.sh [--summary PATH]` → `build/linux-inside.pdf`. Падает (exit≠0), если в логе XeLaTeX есть `Missing character`.
  - `scripts/build_pdf.py --summary PATH --out build/book.md`: читает `SUMMARY.md` по порядку; на `# Часть …` вставляет raw LaTeX `\part{…}`; draft-главы (`[Title]()`) пропускает; разворачивает `{{#include path}}` (путь относительно файла главы), а также `{{#include path:START:END}}` и `{{#include path:anchor}}` в синтаксисе mdBook.
  - `pdf/filter.lua`: ссылки на `*.md` превращает в обычный текст; блоки mdBook `{{#...}}` запрещены после разворачивания (ошибка).
  - `scripts/verify_kernel_quotes.py FILE...`: проверяет код-блоки, у которых первая строка `// linux: <path>` или `/* linux: <path> */`. Файл должен существовать в `.cache/linux-source-7.0.0/`. Каждая непустая строка блока, кроме строк из `...`, `/* ... */`, `// ...`, после нормализации пробелов должна встречаться в этом файле. Exit 1 со списком несовпадений.
  - `scripts/chapter_stats.py FILE`: печатает `words=<N> labs=<M> overview=<yes|no>`. Слова считаются вне код-блоков. `labs` — число заголовков `### Лабораторная работа`. `overview` — есть ли `## Общая картина`. Флаг `--require` даёт exit 1, если `words<10000`, или `labs<3`, или нет overview. Для файла `00-*.md` порог `words<4000`, overview и лабораторные не требуются.
  - `scripts/check.sh [NN]`: (1) `verify_kernel_quotes.py` по всем главам; (2) `make -C examples/NN-*` (или по всем) — target `all` собирает, target `test` запускает примеры без root; (3) при NN — `chapter_stats.py --require`; (4) `build-site.sh`; (5) `build-pdf.sh`; (6) hunspell ru_RU + en_US с персональным словарём `pdf/dictionary.txt` (создать, может быть пустым) по тексту вне кода → `build/spelling-NN.txt`, только предупреждение. Exit≠0 при провале пунктов 1–5.

- [ ] **Step 1: Создать тестовые фикстуры и `tests/run.sh`**

`tests/fixtures/` содержит мини-книгу (`SUMMARY.md` с частью, обычной главой и draft-главой) и главы:
- `good.md`: верная цитата из `kernel/fork.c` с `...` внутри, строка кода в 150 символов, ASCII-схема с `┌─┐│└┘→`, ссылка `[гл. 5](../part-2/05-x.md)`, `{{#include ../ex/hello.c}}`.
- `fake_quote.md`: цитата `// linux: kernel/fork.c` с несуществующей функцией `do_fork_magic()`.
- `bad_glyph.md`: символ, которого нет в шрифтах (например, `🐧`).

`tests/run.sh` проверяет:
- `verify_kernel_quotes.py good.md` → exit 0;
- `verify_kernel_quotes.py fake_quote.md` → exit 1, в выводе `do_fork_magic`;
- `build-pdf.sh --summary` (мини-книга с `good.md`) → exit 0, PDF создан, в `build/book.md` нет `{{#include` и есть текст `hello.c`;
- то же с `bad_glyph.md` → exit≠0 и вывод `Missing character`;
- `chapter_stats.py good.md` печатает `overview=`.

- [ ] **Step 2: Запустить `tests/run.sh` — должен упасть (скриптов нет)**

- [ ] **Step 3: `scripts/setup.sh` и запуск**

Expected: появились `.cache/linux-source-7.0.0/kernel/fork.c`, `.cache/linux-source-7.0.0/tags`, `.cache/tools/apk.static`; `.cache/tools/apk.static --version` печатает версию.

- [ ] **Step 4: Реализовать скрипты, `book.toml`, `pdf/*`**

`book.toml`: `language = "ru"`, `title = "Linux изнутри"`, `[output.html] git-repository-url` пустой, `[output.html.search]` включён, `[build] create-missing = false`.
PDF: класс `book`, `mainfont DejaVu Serif`, `sansfont DejaVu Sans`, `monofont JetBrains Mono` (Scale=0.85), `polyglossia` с русским как основным и английским как вторым языком (переносы для обоих), `fvextra` с `breaklines,breakanywhere` для `Highlighting`, оглавление, `--top-level-division=chapter`, `--highlight-style=tango`, A4.

- [ ] **Step 5: `tests/run.sh` — PASS**

- [ ] **Step 6: `src/SUMMARY.md` со всеми 26 главами как draft-ссылками `- [Title]()`, сгруппированными под заголовками частей; `book.yml` для GitHub Actions**

Workflow: на push в `main` ставит mdBook (бинарник релиза 0.4.52), pandoc, texlive-xetex, texlive-lang-cyrillic, texlive-latex-extra, fonts-dejavu, fonts-jetbrains-mono; запускает `build-site.sh` и `build-pdf.sh`; кладёт PDF в `book/linux-inside.pdf` (ссылка на него — в README и в Предисловии); деплоит `book/` через `actions/upload-pages-artifact` и `actions/deploy-pages`; PDF также загружает как артефакт.
Проверка: `npx --yes js-yaml .github/workflows/book.yml` → печатает JSON без ошибки (PyYAML не установлен).

- [ ] **Step 7: `scripts/build-site.sh` и `scripts/build-pdf.sh` на пустой книге → оба exit 0**

- [ ] **Step 8: README**

Что это за книга. Как собрать локально (`scripts/setup.sh`, `scripts/build-site.sh`, `scripts/build-pdf.sh`, список apt-пакетов). Как включить GitHub Pages: Settings → Pages → Source: GitHub Actions. Где взять PDF.

- [ ] **Step 9: Commit по путям**

```bash
git add -- .gitignore README.md book.toml src scripts pdf tests .github
git commit -m "Каркас книги и конвейер сборки сайта и PDF" -- .gitignore README.md book.toml src scripts pdf tests .github
```

---

### Task 2: Правила книги и механизм автономной работы

**Files:**
- Create: `STYLE.md`, `CLAUDE.md`, `PROGRESS.md`, `prompts/writer.md`, `prompts/reviewer.md`

**Interfaces:**
- Consumes: `scripts/check.sh NN`, `scripts/chapter_stats.py`, соглашение `// linux: <path>` (Task 1).
- Produces:
  - `PROGRESS.md`: таблица `| NN | Глава | Статус | Слов | Лаб | Коммит | Заметки |`. Статусы: `todo`, `writing`, `reviewing`, `done`, `blocked`. Первая строка над таблицей — `Текущая фаза: pilot | autonomous`.
  - `prompts/writer.md`, `prompts/reviewer.md` — шаблоны с плейсхолдерами `{{NN}}`, `{{TITLE}}`, `{{FILE}}`, `{{EXAMPLES_DIR}}`, `{{TOPICS}}`, `{{PREV_CHAPTERS}}`, `{{MODE}}` (`new` | `resume`).

- [ ] **Step 1: `STYLE.md`**

Содержит: всё из Global Constraints. Шаблон главы из спецификации:
- `# NN. Заголовок`;
- `## Общая картина`;
- разделы теории;
- `## Итоги`;
- `## Вопросы для самопроверки`;
- `## Лабораторные работы` с подзаголовками `### Лабораторная работа N. …`: цель, шаги, ожидаемый результат, задания со звёздочкой.

Правила цитирования ядра: первая строка блока `// linux: path`, сокращения только через `...`, после цитаты — разбор построчно. Правила примеров:
- файлы в `examples/NN-slug/`, включаются в главу через `{{#include}}`;
- Makefile с целями `all`, `test`, `clean`;
- `test` запускает только то, что работает без root;
- модули ядра собираются в `all` через kbuild, но не загружаются;
- вывод команд в главе — настоящий, от реального запуска;
- для root-команд — правдоподобный вывод без пометок.

Связность: ссылки на другие главы по номеру («см. главу 5»). Диаграммы — ASCII или box-drawing внутри ```text. Запрещено:
- эмодзи;
- «простыми словами»;
- конспектные списки вместо объяснений;
- обращения к читателю на «ты».

Повествование на «мы».

- [ ] **Step 2: `prompts/writer.md`**

Роль — автор главы. Порядок работы:
1. Прочитать `STYLE.md`.
2. Прочитать `## Общая картина` и `## Итоги` уже готовых глав из `{{PREV_CHAPTERS}}`.
3. Исследовать исходники в `.cache/linux-source-7.0.0` через `grep`, `ctags`, `cscope`.
4. Написать главу и примеры.
5. Прогонять `scripts/check.sh {{NN}}`, пока не пройдёт.

Режим `resume`: файл главы уже есть. Прочитать его и дописать или доработать, не переписывая готовое. Нельзя трогать чужие главы, `PROGRESS.md` и git. Финальный ответ — не больше 15 строк: что написано, слова и лабораторные (вывод `chapter_stats.py`), результат `check.sh`.

- [ ] **Step 3: `prompts/reviewer.md`**

Роль — строгий рецензент, глава написана не им. Чек-лист: соответствие `STYLE.md`; «Общая картина» действительно даёт карту темы; полнота теории против `{{TOPICS}}` и против того, что важно в 7.0; разжёванность (каждое понятие введено до использования); техническая точность; цитаты сверены с исходниками (не только скриптом — по смыслу); примеры осмысленны; лабораторные выполнимы; термины на английском; комментарии на английском. Исправляет сам, прямо в файлах. Затем `scripts/check.sh {{NN}}`. Финальный ответ — не больше 15 строк: что исправлено, итог `check.sh`.

- [ ] **Step 4: `CLAUDE.md` — инструкция оркестратору**

1. Прочитать `PROGRESS.md`.
2. Если фаза `pilot` и глава 03 в статусе `done` — остановиться и ждать заказчика.
3. Взять первую главу в порядке `03, 00, 01, 02, 04, 05 … 25`, у которой статус не `done`/`blocked`.
4. Цикл на главу: `writing` → агент-автор (`general-purpose`, `MODE=resume`, если файл существует) → `check.sh NN`. Если провал — до 2 возвратов автору через SendMessage, иначе `blocked` с причиной и переход к следующей главе. Затем `reviewing` → агент-рецензент → `check.sh NN` → в `SUMMARY.md` draft-ссылка заменяется на путь файла → `PROGRESS.md` `done` с цифрами из `chapter_stats.py` → коммит по путям `src/<part>/NN-*.md examples/NN-* src/SUMMARY.md PROGRESS.md` с сообщением `Глава NN: <Заголовок>`.
5. Главы не писать самим, файлы глав в контекст не читать — только отчёты агентов и вывод скриптов.
6. Никакого push; не трогать staged-файлы заказчика.

- [ ] **Step 5: `PROGRESS.md`** — все 26 глав в статусе `todo`, фаза `pilot`.

- [ ] **Step 6: Проверка — плейсхолдеры в шаблонах**

Run: `grep -o '{{[A-Z_]*}}' prompts/*.md | sort -u`
Expected: ровно `{{EXAMPLES_DIR}} {{FILE}} {{MODE}} {{NN}} {{PREV_CHAPTERS}} {{TITLE}} {{TOPICS}}`.

- [ ] **Step 7: Commit по путям**

```bash
git add -- STYLE.md CLAUDE.md PROGRESS.md prompts
git commit -m "Правила книги и механизм автономной работы" -- STYLE.md CLAUDE.md PROGRESS.md prompts
```

---

### Task 3: Пробная глава 03 «Системные вызовы» → остановка для заказчика

**Files:**
- Create: `src/part-1-foundation/03-syscalls.md`, `examples/03-syscalls/*`
- Modify: `src/SUMMARY.md`, `PROGRESS.md`

**Interfaces:**
- Consumes: всё из Task 1–2.

- [ ] **Step 1: Выполнить цикл главы из `CLAUDE.md` для NN=03**

Темы: путь от glibc до `entry_SYSCALL_64`, ABI регистров x86-64, `syscall` instruction, MSR_LSTAR, `do_syscall_64`, `sys_call_table` и `SYSCALL_DEFINE`, возврат и errno, `syscall(2)` вручную и через inline asm, vDSO (`clock_gettime`), `strace` и `ptrace`, стоимость системного вызова, seccomp как фильтр на этом пути (кратко, со ссылкой на главу 22).

- [ ] **Step 2: Проверка**

Run: `scripts/check.sh 03 && python3 scripts/chapter_stats.py --require src/part-1-foundation/03-syscalls.md`
Expected: exit 0; `words>=10000 labs>=3 overview=yes`; PDF `build/linux-inside.pdf` собран.

- [ ] **Step 3: Commit (по процедуре `CLAUDE.md`)**

- [ ] **Step 4: СТОП. Показать заказчику**

Путь к главе, к PDF, цифры. Спросить про тон, глубину, плотность и оформление. Внести правки в `STYLE.md`, prompts и главу. После «ок» перевести `PROGRESS.md` в фазу `autonomous`, сделать коммит и попросить перезапустить сессию с `--dangerously-skip-permissions`.

---

### Task 4…28: Главы 00, 01, 02, 04, 05 … 25 (по одной задаче на главу)

Каждая глава — отдельная задача. Все они выполняются одной и той же процедурой из `CLAUDE.md`, шаг 4. Темы берутся из спецификации.

- [ ] **Step 1:** цикл главы (автор → `check.sh` → рецензент → `check.sh`).
- [ ] **Step 2:** `scripts/check.sh NN` → exit 0, `chapter_stats.py --require` → exit 0.
- [ ] **Step 3:** `SUMMARY.md`, `PROGRESS.md`, коммит `Глава NN: <Заголовок>` по путям.

Особые указания:
- **00:** без «Общей картины». Пояснить, как читать книгу, как подготовить окружение (список apt из README, `scripts/setup.sh`), как ходить по исходникам ядра (ctags, cscope, `git grep`-подобный `grep -rn`), версию ядра 7.0. Минимум слов для неё — 4000 (`chapter_stats.py` знает исключение для 00).
- **20:** модуль hello, символьное устройство с `read`/`write`/`ioctl`, `/proc`- и `/sys`-интерфейсы. Все модули собираются через kbuild в `make all`.
- **25:** реально собрать `.deb` (`dpkg-deb --build` и `dpkg-buildpackage`), `.rpm` (`rpmbuild`), `.apk`-разбор через `.cache/tools/apk.static`. Разобрать `ar`/`cpio`/`tar` внутри пакетов, `/var/lib/dpkg`, rpmdb, maintainer scripts, решатель зависимостей apt, подписи.

---

### Task 29: Финальная проверка книги

- [ ] **Step 1:** `scripts/check.sh` (все главы) → exit 0.
- [ ] **Step 2:** В `SUMMARY.md` не осталось draft-ссылок: `grep -c ']()' src/SUMMARY.md` → `0`.
- [ ] **Step 3:** Сводка по `build/spelling-*.txt`. Явные опечатки исправить, термины добавить в `pdf/dictionary.txt` (персональный словарь hunspell, подключается в `check.sh`).
- [ ] **Step 4:** Агент-рецензент на связность всей книги. Читает «Общую картину» и «Итоги» всех глав. Ищет противоречия, повторы и битые ссылки «см. главу N» и правит их.
- [ ] **Step 5:** `PROGRESS.md` — итоговая статистика: слова по главам и число страниц PDF из строки лога XeLaTeX `Output written on … (N pages)`. Коммит.
- [ ] **Step 6:** Отчёт заказчику: что готово, что `blocked` и почему, как пушить и включить Pages.
