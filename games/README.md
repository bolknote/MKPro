# MK-61 Program Catalog

This directory contains MK-61 program listings and their companion
documentation. Most entries are games, but the collection also includes
trainers, experiments, and utility programs.

Each entry is a `<slug>.txt`/`<slug>.md` pair stored in one primary section:

`action`, `adventure`, `arcade`, `educational`, `gambling`, `logic`,
`simulation`, `sports`, `strategy`, or `utilities`.

Themes, provenance, and series are metadata rather than additional directory
levels. The full taxonomy and field rules are documented in
[Game Catalog Organization](../docs/22-game-catalog-organization.md).

## Суффиксы имён файлов

Метка относится к конкретному листингу. Ставим её в конце имени, после
названия, автора, года или номера версии, перед `.txt` и `.md`. Так обе части
пары сортируются по названию игры. Заголовок в карточке сохраняет авторское название.

| Суффикс | Когда ставим | Пример |
| --- | --- | --- |
| Без суффикса | Сохранился исторический листинг для МК-61, МК-52 или родственной модели. | [Качели](logic/kacheli-romanovskis-1987.md) |
| `-port` | Перенесли программу с другой платформы, например с TI-59. | [Солитер](logic/solitaire-classen-1983-port.md) |
| `-adapt` | Переработали для МК-61 команды родственного калькулятора или реализовали книжные правила калькуляторной игры. | [Асим](logic/asim-trokhimenko-lyubich-1985-adapt.md) |
| `-recon` | Воссоздали утраченный листинг по воспоминаниям, описанию или другим свидетельствам. | [Подводная лодка](simulation/podvodnaya-lodka-lazarev-recon.md) |
| `-modern` | Автор в наше время написал игру для МК-61/52 или выпустил собственную переработку старой игры. | [Wumpus](adventure/wumpus-modern.md) |

Выбираем один суффикс по происхождению версии. Для перепечатки или оцифровки
учитываем происхождение самого листинга. Если его ещё предстоит установить,
оставляем имя без метки.

## Manifest

[manifest.tsv](./manifest.tsv) is the authoritative catalog index. Its columns
are:

`program`, `description`, `title`, `author`, `real_name`, `source_url`, `kind`,
`section`, `tags`, `collection`, `series`

`program` and `description` are paths relative to this directory. Do not derive
a catalog path from a basename: read it from the manifest.

## Adding or Importing an Entry

1. Choose exactly one primary section.
2. Put the `.txt` listing and `.md` description together in that section.
3. Document all register initialization, switch settings, and the first launch
   command. For emulator saves, distinguish required setup from incidental
   saved state.
4. Add one manifest row with the same section in both paths and in `section`.
   Keep rows in alphabetical order by section and filename stem.
5. Keep tags sorted and use source or collection metadata for provenance.
6. Run:

   ```sh
   node scripts/validate-games-catalog.cjs
   ```

The import scripts stage generated files under `tmp/imports/`; they do not
publish source-named directories inside the catalog. Review and classify their
output before adding it here.

Do not maintain a program total manually in this file. The validator derives
counts from both the manifest and the filesystem.
