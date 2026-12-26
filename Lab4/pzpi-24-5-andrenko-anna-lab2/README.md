# ЛР3. Бізнес-логіка та адміністрування серверної частини системи для проведення квестів

Продовження ЛР2: ASP.NET Core Web API (.NET 10), Entity Framework Core 10, PostgreSQL 18.
Структура бази даних не змінилася, тому нова міграція не потрібна.

## Запуск

```bash
docker compose up -d                                            # або власний PostgreSQL 18
dotnet run --project src/QuestSystem.Api --launch-profile https
dotnet test
```

Swagger UI: https://localhost:7180/swagger. Адміністратор: `admin@quest.local` / `Admin123!`.
Демонстраційний сценарій: `samples/seven-wonders.json` (запит `POST /api/scenarios/import`).

## Бізнес-логіка (`Services/Game`, `Services/EventService.cs`)

- Станція відкривається, коли виконано умови **всіх** вхідних переходів (`Completed` або `MinScore`).
- Станція без активації та завдання (зазвичай старт і фінал) виконується автоматично.
- Бали = max(0, бали станції − штрафи за відкриті підказки). Після закінчення часу станції
  зараховується частка `lateCompletionPercent`.
- Подія, прогрес і бали зберігаються в одній транзакції; рядок команди блокується (`FOR NO KEY UPDATE`).
- Пауза не зменшує час сесії та завдань. Сесія завершується, коли фінішували всі команди або сплив час.
- Граф перевіряється моделюванням найкращого проходження: цикли, недосяжні станції та пороги балів.
- Індекс складності станції: D = 100·(0,35·E + 0,25·T + 0,20·H + 0,20·U).

Дані події (`payload`): `{"code": "…"}` для CodeScanned, `{"answer": "…"}` для AnswerSubmitted,
`{"sequence": "open,press,tilt"}` для DeviceActionDetected. DeviceTaskStarted і HintRequested даних не потребують.

## Табло в реальному часі (`Realtime`, `wwwroot/scoreboard.html`)

Хаб SignalR `/hubs/session`: метод `Subscribe(sessionId)`, подія `ScoreboardChanged`. Сторінка табло:
https://localhost:7180/scoreboard.html (вхід організатора або адміністратора).

## Чернетки Gemini (`Services/Llm`)

Чернетка змінює сценарій лише після погодження автором. Текст, що розкриває відповідь, не погоджується.
До Gemini передаються тільки матеріали автора. Ключ зберігається поза репозиторієм у User Secrets:

```bash
dotnet user-secrets set "Gemini:ApiKey" "<ключ>" --project src/QuestSystem.Api
```

Модель задає `Gemini:Model` у `appsettings.json`. Без ключа решта системи працює як звичайно.

## Нові методи API

| Метод | Призначення | Доступ |
|---|---|---|
| `GET /api/versions/{id}/validation` | перевірка графа | автор, організатор |
| `GET /api/versions/{id}/export`, `POST /api/scenarios/import` | експорт та імпорт сценарію | автор |
| `GET /api/teams/{id}/state` | бали, відкриті станції, підказки | гравець, організатор |
| `POST /api/teams/{id}/adjustments` | ручне виправлення балів | організатор |
| `GET /api/sessions/{id}/analytics` | аналіз проходження | організатор |
| `GET /api/users/me/export` | вивантаження персональних даних | користувач |
| `GET, POST /api/versions/{id}/drafts` | перелік і створення чернеток Gemini | автор |
| `POST /api/drafts/{id}/approve`, `/reject` | погодження або відхилення чернетки | автор |
| `GET, PUT /api/admin/settings` | налаштування системи | адміністратор |
| `/api/admin/backups` | створення, завантаження, відновлення копій | адміністратор |
| `/api/admin/certificates` | створення, імпорт, вибір сертифіката HTTPS | адміністратор |

Службові файли зберігаються в `src/QuestSystem.Api/App_Data` і не потрапляють до репозиторію.
Резервні копії містять хеші паролів, тому передавати їх стороннім не можна.
