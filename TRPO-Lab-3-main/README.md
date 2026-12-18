# Лабораторная работа №3 — вариант 26

Серверный endpoint вычисляет НОД и НОК двух натуральных чисел.

## Требования
- macOS
- CLion
- Xcode Command Line Tools (компилятор C++)
- CMake
- Git

## Сборка
Откройте папку проекта в CLion и дождитесь конфигурации CMake. Либо выполните в Terminal:

```bash
cmake -S . -B build
cmake --build build
./build/autosalon_server
```

При первой сборке CMake FetchContent загрузит cpp-httplib и nlohmann/json.

## Проверка
- Swagger UI: `http://localhost:8080/swagger` (интерфейс загружается с CDN; для отображения требуется интернет)
- Endpoint: `POST http://localhost:8080/gcd-lcm`
- Health check: `GET http://localhost:8080/health`

Тело запроса:
```json
{"A": 24, "B": 18}
```

Ожидаемый ответ:
```json
{"A":24,"B":18,"gcd":6,"lcm":72}
```

## Swagger
Файл спецификации находится в `docs/openapi.yaml`. Для демонстрации его можно открыть через Swagger Editor (`https://editor.swagger.io/`) либо настроить Swagger UI как отдельную статическую страницу. Сам серверный endpoint и спецификация подготовлены раздельно.


---

# Лабораторная работа №4 — информационная система автосалона

Работа ведётся в отдельной ветке `feature/lab4-autosalon`. Функция варианта 26 (НОД/НОК) сохранена как отдельная демонстрационная операция.

## Структура материалов ЛР4

- `sql/00_create_database.sql` — создание базы данных `autosalon`.
- `sql/01_schema.sql` — схема PostgreSQL 16: справочники статусов, комплектации, автомобили, заявки и аккаунты.
- `sql/02_seed.sql` — начальные справочники и демонстрационные автомобили.
- `docs/openapi-autosalon.yaml` — контракт HTTP/JSON API автосалона.
- `src/middleware.hpp` — вспомогательные компоненты проверки роли (403) и ограничения частоты запросов (429).

## Развёртывание базы данных

Сначала выполните скрипт создания БД из административного подключения PostgreSQL:

```bash
psql -U postgres -d postgres -f sql/00_create_database.sql
```

Затем примените схему и демонстрационные данные:

```bash
psql -U postgres -d autosalon -f sql/01_schema.sql
psql -U postgres -d autosalon -f sql/02_seed.sql
```

Скрипт схемы использует расширение `pgcrypto` для генерации UUID. Для запуска требуются права на создание расширения.

## Контракт API

Спецификация автосалона находится в `docs/openapi-autosalon.yaml`. Базовый префикс API: `/api/v1`. Успешные ответы имеют оболочку `data`, ошибки — `error.code`, `error.message`, `error.details`.

Для учебного стенда в спецификации описан заголовок `X-User-Id`. Его нельзя считать безопасной аутентификацией в публичной сети: в реальном развёртывании идентификатор должен устанавливаться сервером после проверки сессии или токена.

## Статус реализации

SQL-схема, демонстрационное наполнение, OpenAPI-контракт и вспомогательные middleware добавлены в ветку ЛР4. Серверные обработчики автосалона, подключение PostgreSQL, проверка паролей и интеграционные проверки должны быть реализованы и проверены отдельно; наличие описания endpoint в OpenAPI само по себе не означает, что endpoint уже работает.

## Сборка на Windows (Visual Studio 2022)

1. Установите PostgreSQL 16 с компонентами Server и Command Line Tools.
2. Убедитесь, что CMake и Git доступны в PowerShell.
3. Откройте PowerShell в каталоге `TRPO-Lab-3-main`.
4. Если CMake не находит PostgreSQL, укажите путь к каталогу установки, например:

```powershell
$env:CMAKE_PREFIX_PATH = "C:\Program Files\PostgreSQL\16"
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

Если PostgreSQL установлен в другом каталоге, замените путь. CMake должен найти заголовок `libpq-fe.h` и библиотеку `libpq`.

## Настройка базы и администратора

Выполните из каталога проекта:

```powershell
psql -U postgres -d postgres -f sql/00_create_database.sql
psql -U postgres -d autosalon -f sql/01_schema.sql
psql -U postgres -d autosalon -f sql/02_seed.sql
psql -U postgres -d autosalon -f sql/03_auth_tokens.sql
```

Создайте администратора, задав собственные значения (не используйте демонстрационный пароль из документации):

```powershell
psql -U postgres -d autosalon -v admin_email="admin@autosalon.local" -v admin_password="ВАШ_СЛОЖНЫЙ_ПАРОЛЬ" -v admin_full_name="Администратор" -f sql/04_create_admin.sql
```

Настройте строку подключения PostgreSQL для текущего окна PowerShell:

```powershell
$env:DATABASE_URL = "host=localhost port=5432 dbname=autosalon user=postgres password=ВАШ_ПАРОЛЬ"
$env:AUTOSALON_DEV_TOKENS = "1"
```

Переменная `AUTOSALON_DEV_TOKENS=1` включает возврат одноразовых токенов подтверждения email и сброса пароля в ответе API только для локальной отладки. Не включайте её на публичном сервере. В текущем учебном варианте отправка писем не подключена.

Запустите сервер из корня проекта:

```powershell
.\build\Release\autosalon_server.exe
```

Откройте:
- Swagger UI: `http://localhost:8080/swagger`
- OpenAPI YAML: `http://localhost:8080/openapi.yaml`
- Health check: `http://localhost:8080/health`

## Реализованные маршруты в текущей версии

- `POST /api/v1/auth/register`, `POST /api/v1/auth/confirm-email`, `POST /api/v1/auth/login`
- `POST /api/v1/auth/password/forgot`, `POST /api/v1/auth/password/reset`
- `GET /api/v1/vehicles`, `GET /api/v1/vehicles/{vehicleId}`
- `POST /api/v1/requests`, `GET /api/v1/requests`
- `GET /api/v1/operator/requests`, `PATCH /api/v1/operator/requests/{requestId}`
- `GET/POST /api/v1/admin/vehicles`, `GET/POST /api/v1/admin/trims`, `GET/POST /api/v1/admin/operators`
- `GET /health`, `GET /swagger`, `GET /openapi.yaml`, `POST /gcd-lcm`

## Ограничения текущей учебной реализации

- `X-User-Id` используется как упрощённый идентификатор пользователя по условию лабораторной. Сам по себе этот заголовок не защищён от подмены; не публикуйте сервер в интернет без полноценной сессионной аутентификации.
- Отправка писем не настроена: токен подтверждения/сброса доступен только при включённой локальной переменной `AUTOSALON_DEV_TOKENS=1`.
- Перед сдачей необходимо выполнить сборку, SQL-скрипты и ручные API-тесты на целевой машине, а результаты и скриншоты добавить в отчёт. Автоматическая проверка сборки в этой среде не выполнялась.
