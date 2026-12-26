# Linux изнутри

Большая учебная книга на русском языке об устройстве Linux: ядро, процессы, память, файловые системы, сеть, изоляция, трассировка, пакеты и компоновка. Читателю предполагается знание C и консоли; вся практика построена на консольных командах и небольших программах на C. Сайт собирается mdBook, PDF — pandoc и XeLaTeX.

## Где читать

- Сайт: GitHub Pages этого репозитория.
- PDF: `linux-inside.pdf` рядом с сайтом (ссылка вида `<адрес сайта>/linux-inside.pdf`), а также артефакт workflow `linux-inside-pdf`.

## Сборка локально

Пакеты (Debian/Ubuntu):

```sh
sudo apt install pandoc texlive-xetex texlive-lang-cyrillic texlive-latex-extra \
    fonts-dejavu fonts-jetbrains-mono hunspell hunspell-ru gcc make universal-ctags cscope \
    linux-source linux-headers-$(uname -r) nodejs npm mupdf-tools qemu-system-x86
```

mdBook 0.4.52 ставится бинарником с https://github.com/rust-lang/mdBook/releases.

```sh
scripts/setup.sh        # исходники ядра, tags, cscope, apk.static в .cache/
scripts/build-site.sh   # сайт -> book/
scripts/build-pdf.sh    # PDF  -> build/linux-inside.pdf
scripts/check.sh [NN]   # полная проверка (всех глав или главы NN)
tests/run.sh            # тесты конвейера сборки
```

## GitHub Pages

Settings -> Pages -> Source: GitHub Actions. После push в `main` workflow `.github/workflows/book.yml` собирает сайт и PDF и публикует `book/`.

## Структура

- `src/` — главы; порядок задаёт только `src/SUMMARY.md`.
- `examples/NN-slug/` — полные исходники примеров (`make all`, `make test`).
- `scripts/`, `pdf/`, `tests/` — конвейер сборки.
