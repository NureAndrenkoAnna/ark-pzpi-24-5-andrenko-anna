# ЛР2. Серверна частина програмної системи для організації та проведення квестів

База даних (PostgreSQL 18, Entity Framework Core 10) і прикладний програмний інтерфейс REST
(ASP.NET Core Web API, .NET 10) з автентифікацією JWT, ключами IoT-станцій, локалізацією
українською та англійською й описом OpenAPI (Swagger UI).

## Структура

```
QuestSystem.slnx
docker-compose.yml               PostgreSQL 18 для розробки
src/QuestSystem.Api/
  Domain/                        сутності (14 таблиць) і переліки
  Data/                          QuestDbContext, конфігурації таблиць, початкові дані
  Infrastructure/Auth/           JWT, автентифікація пристроїв за ключем, поточний користувач
  Infrastructure/Errors/         AppException, централізована обробка помилок (ProblemDetails)
  Infrastructure/Localization/   повідомлення uk/en, формат часу, одиниць, сортування
  Infrastructure/OpenApi/        схеми автентифікації в описі OpenAPI
  Dtos/                          об'єкти запитів і відповідей
  Services/                      прикладна логіка
  Controllers/                   REST-контролери
tests/QuestSystem.Tests/         тести xUnit
```

## Запуск

Потрібні .NET 10 SDK і Docker Desktop (або встановлений PostgreSQL 18).

```bash
# 1. База даних
docker compose up -d

# 2. Інструмент міграцій (один раз)
dotnet tool install --global dotnet-ef

# 3. Початкова міграція (один раз; створює теку src/QuestSystem.Api/Migrations)
dotnet ef migrations add InitialCreate --project src/QuestSystem.Api

# 4. Запуск сервера (у середовищі Development міграції застосовуються автоматично)
dotnet run --project src/QuestSystem.Api --launch-profile https
```

Swagger UI: https://localhost:7180/swagger, опис OpenAPI: https://localhost:7180/openapi/v1.json.

Під час першого запуску створюється адміністратор `admin@quest.local` / `Admin123!`
(налаштування `Seed` у `appsettings.Development.json`).

Тести: `dotnet test`.

## Ресурси API

| Ресурс | Призначення |
|---|---|
| `POST /api/auth/register`, `POST /api/auth/login` | реєстрація, вхід, маркер JWT |
| `/api/users/me`, `/api/users/me/settings`, `/api/users/me/locale-preview` | профіль, мова, часовий пояс, одиниці; демонстрація локалізації |
| `DELETE /api/users/me` | анонімізація персональних даних (GDPR) |
| `/api/users`, `/api/users/{id}/roles`, `/api/users/{id}/active` | керування користувачами (адміністратор) |
| `/api/scenarios`, `/api/scenarios/{id}/versions` | сценарії; нова версія-чернетка як копія останньої |
| `/api/versions/{id}`, `/api/versions/{id}/publish` | версії, публікація (організатор) |
| `/api/versions/{id}/graph`, `/stations`, `/transitions`, `/api/stations/{id}/hints` | граф квесту |
| `/api/sessions`, `/api/sessions/{id}/status`, `/api/sessions/join` | сесії, зміна стану, пошук за кодом |
| `/api/sessions/{id}/teams`, `/api/teams/{id}/join` | команди та приєднання гравців |
| `POST /api/events` | запис події (JWT гравця або ключ пристрою), захист від повторів |
| `/api/sessions/{id}/events`, `/api/sessions/{id}/results` | журнал подій, рейтинг команд |
| `/api/devices`, `/api/devices/{id}/binding`, `/api/devices/me/config` | IoT-станції, прив'язка, налаштування станції |

Мова відповіді: параметр `?culture=en-US`, мова з профілю користувача або заголовок `Accept-Language`.

## Сценарій перевірки для відеозапису

1. Вхід адміністратором, реєстрація автора й організатора (`/api/auth/register`).
2. Автор створює сценарій, додає станції Start і Final, перехід між ними, підказку.
3. Спроба додати перехід до станції іншої версії → 400 `StationNotInVersion`.
4. Організатор публікує версію; спроба змінити опубліковану версію → 409 `VersionNotEditable`.
5. Організатор створює сесію, команду, запускає сесію (`PATCH /status` → Running).
6. Гравець реєструється, знаходить сесію за кодом, приєднується до команди.
7. Гравець надсилає подію `CodeScanned` → 201; той самий запит ще раз → 200, `duplicate: true`.
8. Адміністратор реєструє пристрій, організатор прив'язує його до станції; запит
   `GET /api/devices/me/config` і `POST /api/events` з заголовком `X-Device-Key`.
9. Організатор призупиняє сесію; нова подія → 409 `SessionNotRunning`.
10. Журнал подій і рейтинг; `GET /api/users/me/locale-preview` для `uk`, `en-US`, `en-GB`.
11. Перегляд таблиць і обмежень у PostgreSQL (`docker exec -it questsystem-db psql -U quest -d questsystem`, `\d "Transitions"`).

## Межі ЛР2

Перевірка відповідей, нарахування балів, відкриття станцій за переходами, повна валідація графа,
SignalR, модуль LLM та функції адміністрування (резервні копії, експорт та імпорт, сертифікати)
реалізуються в ЛР3. У ЛР2 події записуються з результатом `Info`.
