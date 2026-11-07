# Git в PowerShell: как забирать нашу ветку

Короткий ответ на вопрос «напишу `cd C:\Users\jerre\Desktop\HermesUI`, потом
`git pull` — и файлы обновятся?».

**`git pull` сам по себе НЕ обновит рабочую папку до нашей ветки, если папка
находится не на этой ветке.** `pull` = «забрать изменения той ветки, на
которой я сейчас стою». Поэтому сначала надо убедиться, что вы стоите на
`arena/d3ef485d-ptp-hermes`, а не на `main`.

Ветки в репозитории:

| ветка | что в ней |
|---|---|
| `main` | база, наша работа в неё ещё не влита |
| `arena/d3ef485d-ptp-hermes` | **наша ветка** — вся работа по Гермесу, PR #1 |

---

## 1. Один раз: клонировать именно нашу ветку

Если папки ещё нет:

```powershell
cd C:\Users\jerre\Desktop
git clone --branch arena/d3ef485d-ptp-hermes https://github.com/jerremypitt-wq/ptp-hermes.git HermesUI
cd HermesUI
```

`--branch` сразу переключает на нужную ветку, и она начинает «следить» за
сервером (`origin/arena/d3ef485d-ptp-hermes`). Дальше достаточно `git pull`.

## 2. Каждый раз: забрать обновления

```powershell
cd C:\Users\jerre\Desktop\HermesUI
git status                 # на какой ветке я стою и не грязно ли
git pull                   # забрать новое из НАШЕЙ ветки
```

Если `git status` пишет `On branch arena/d3ef485d-ptp-hermes` — всё
правильно, `git pull` подтянет последние коммиты.

### Если папка уже была склонирована раньше (с `main`)

```powershell
cd C:\Users\jerre\Desktop\HermesUI
git status                              # посмотреть, что за ветка
git fetch origin                        # узнать про ветки на сервере
git switch arena/d3ef485d-ptp-hermes    # переключиться на нашу
git pull
```

`git switch` не даст переключиться, если есть незакоммиченные правки, —
это защита, а не ошибка (см. раздел 4).

### Если просят «укажи ветку»

Git не знает, что тянуть (`There is no tracking information for the current
branch`):

```powershell
git pull origin arena/d3ef485d-ptp-hermes
```

и один раз закрепить, чтобы дальше работало просто `git pull`:

```powershell
git branch --set-upstream-to=origin/arena/d3ef485d-ptp-hermes
```

---

## 3. Как проверить, что приехало именно наше

```powershell
git log --oneline -5
```

В верхушке должны быть наши коммиты (`Три отдельные прошивки…`,
`Книжная ориентация только у 3.5"…`), а не `Merge pull request #3 …`.

Быстрая проверка по файлам — они есть только в нашей ветке:

```powershell
Test-Path docs\GERMES.md, docs\screens\menu_800x480.png, tools\build\check.sh
```

Три `True` — вы на нашей ветке.

---

## 4. Если `git pull` отказывается: «local changes would be overwritten»

Это значит, что вы (или сборка) изменили файлы, которые ветка тоже меняет.
`pull` не хочет их молча затирать.

**Посмотреть, что именно изменено:**

```powershell
git status --short
```

| буква слева | что значит |
|---|---|
| `M` | файл изменён |
| `??` | новый файл (git про него ещё не знает) |
| `D` | файл удалён |
| `RM` | переименован и изменён |

**Варианты, от безопасного к решительному:**

```powershell
# а) спрятать свои правки, забрать обновления, вернуть правки
git stash push -m "мои правки"
git pull
git stash pop                # если конфликт - git скажет, какие файлы

# б) свои правки не нужны - выбросить ТОЛЬКО изменённые файлы
git restore .                # вернуть отслеживаемые файлы к коммиту

# в) вернуть папку точно к состоянию сервера (стирает ВСЁ лишнее)
git fetch origin
git reset --hard origin/arena/d3ef485d-ptp-hermes
git clean -fd                # плюс удалить новые файлы, которых нет в ветке
```

> `git reset --hard` и `git clean -fd` необратимы: несохранённые правки
> пропадут. Перед ними полезно сделать `git stash push -m "backup"` или
> просто скопировать папку.

Артефакты сборки (`build`, `.pio`, `firmware-hz`, `node_modules`) в git не
лежат, `git clean -fd` их тоже удалит — после этого первый `build.bat`
соберёт всё заново.

---

## 5. PowerShell: частые грабли

- **`git` не найден** — поставьте Git for Windows (git-scm.com), затем
  закройте и откройте PowerShell заново.
- **Кракозябры вместо русских букв** в `git log`:
  ```powershell
  git config --global i18n.logOutputEncoding utf-8
  git config --global i18n.commitEncoding utf-8
  chcp 65001
  ```
- **`dubious ownership` / отказ работать** после копирования папки с другого
  компьютера:
  ```powershell
  git config --global --add safe.directory C:/Users/jerre/Desktop/HermesUI
  ```
- **Длинные пути** (`Filename too long`) при checkout:
  ```powershell
  git config --global core.longpaths true
  ```
- **Нужен пароль/токен.** GitHub больше не принимает пароль от аккаунта.
  Проще поставить [GitHub CLI](https://cli.github.com) и один раз выполнить
  `gh auth login` — тогда `git pull` работает без ввода токена.
- **Хочу просто скачать файлы, без git** — на странице ветки на GitHub:
  `Code` → `Download ZIP`. Но тогда обновлять придётся вручную каждый раз.

---

## 6. Полезное на каждый день

```powershell
git status                 # где я, что изменено
git pull                   # забрать новое
git log --oneline -10      # что приехало
git switch main            # уйти на базу (наша работа там ещё не влита!)
git switch arena/d3ef485d-ptp-hermes   # вернуться на нашу ветку
git diff                   # что я изменил, но ещё не закоммитил
```

**Важно про `main`:** пока PR #1 не влит, в `main` нашей работы нет. Если
переключиться на `main` и запустить сборку, соберётся старая версия (ПДА
«Горизонт», до переименования в «Гермес»). Для работы всегда возвращайтесь
на `arena/d3ef485d-ptp-hermes`.

**Ветку в PowerShell удобно видеть сразу** (в профиль `$PROFILE`):

```powershell
function prompt {
    $b = git branch --show-current 2>$null
    if ($b) { "PS $PWD [$b]> " } else { "PS $PWD> " }
}
```
