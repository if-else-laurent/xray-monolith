# Движок бесшовного мира: справка для агентов

Форк X-Ray Monolith (`if-else-laurent/xray-monolith`) для сборки kyshtym_toddler — бесшовный мир на Anomaly 1.5.3 и GAMMA.
Пользователю отвечать по-русски; комментарии в коде и коммиты — по-английски.

Этот файл — правила агента, который правит сам движок. Агент в этой папке не видит правил репозитория сборки
`~/kyshtym-toddler-zone` (там `AGENTS.md`, `docs/engine-compat.md`, почему так — `docs/decisions/engine.md`), а без них
работа по движку теряла правила (решение пользователя 22.12 01:51, #1006). Блок между метками ниже — дословная копия
`.claude/rules/engine.md` репозитория сборки: правится там, сюда — `python3 tools/engine_agents.py sync <эта папка>`;
расхождение ловит `check.py` (`test_engine_agents`).

## Где что

| Что | Где |
|---|---|
| Исходники | `src/` (линия свежего Monolith собирается `src/engine-vs2026.sln`, VS2026 в Parallels); шейдеры и скрипты движка — `gamedata/` |
| Записки форка | `docs/` (`DXML.md`, `axr_main.md`, `env_mods.md`, `shader_bus.md`, `spawn_overlays.md`) |
| Чей дефект, журнал правок по среде | `~/kyshtym-toddler-zone/docs/engine-compat.md`, «Где что чинится» |
| Проверка ветки перед швами | агент `engine-contract` и `tools/checks/engine_contract.py` репозитория сборки |
| Сборки, что где стоит | `~/kyshtym-toddler-zone/archives/engine/`; у места — `own-build/world/seams/*.json`, sha1 exe |

## Нельзя

- **GAMMA не трогать:** бутылка `Anomaly GAMMA` — только чтение; идёт его игра — не запускать свою.
- **Ничего не скачивать** без его слова; в git — никогда файлы игры, архивы, сборки.
- **Слить в линию, push в `fork`, взять из `origin`** — только по его слову (исключение — блок ниже).

<!-- kt-engine-shared:begin — правится здесь, в движок — `python3 tools/engine_agents.py sync <папка движка>` -->
## Общее с движком (копия — `AGENTS.md` форка, держать в согласии)

- **Только форк:** удалённый `fork` (`if-else-laurent/xray-monolith`); с `origin` (Monolith) — ни `fetch`, ни `pull`, ни `push`;
  взять из Monolith — по слову пользователя. Push в `fork` — его слово; без слова — только ветка `kt-*` для Actions, пока
  стоит `~/.kt-zone/mac1-busy` или живой `~/.kt-zone/actions-ok` (`~/kyshtym-toddler-zone/docs/decisions/hard-rules.md`,
  «Слово пользователя»).
- **Линия одна — свежий Monolith** со слоями А (только wine, Windows не трогать) / Б (GAMMA без мира) / В (мир); ночи тоже
  (отсечка 22.12, #974). Новые правки — только сюда; `xray-monolith-seamless`, ветка `seamless-world` — только сверка необычного.
- **Правка — ветка `kt-<что>-<N>` в своей папке** (`git worktree add ~/X-monolith/xray-monolith-<N> <основа>`), основа — ветка
  кандидата `kt-NNNN-pack-*` из `~/kyshtym-toddler-zone/docs/decisions/engine.md`, «Отсечка»; слить в линию (пачка
  `kt-NNNN-pack-*` или голова модуля `kt-925-*`) — после ревью агента `engine-contract`, без слова пользователя (22.12
  02:56: «Пушить и форкать только по моему слову. Все остальное можешь делать.»), до того, как швы её назовут (#488).
- **Сначала чей дефект:** есть ли он без мира (чистая Anomaly) и без модов GAMMA. Коммит — заголовок `kt (#N, <цель>): что`,
  последняя строка `Target: Anomaly | GAMMA | Monolith | world` (только документы — `docs`;
  `~/kyshtym-toddler-zone/docs/engine-compat.md`, «Где что чинится»); по-английски, с причиной.
- **Сборка** — из репозитория сборки: `KT_ENGINE=<папка> sh tools/sdk/build_engine.sh` (Parallels, замок `engine` берёт сам);
  идёт его игра, Мак 1 занят или замок держит другая сборка — Actions форка (`gh workflow run gamma-mt-fix.yml`,
  `tools/sdk/fetch_engine.sh`); под его игрой Parallels нельзя (хук). Готовые —
  `~/kyshtym-toddler-zone/archives/engine/<имя>-<коммит>-local/`.
- **Перед швами** — агент `engine-contract` (ревью ветки); какой движок стоит у места —
  `~/kyshtym-toddler-zone/own-build/world/seams/*.json`, sha1 exe, не по памяти.
<!-- kt-engine-shared:end -->
