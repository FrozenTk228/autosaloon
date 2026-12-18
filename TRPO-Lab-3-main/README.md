# Информационная система автосалона — лабораторные работы №3–4

Проект на C++17. Функция варианта 26 (вычисление НОД/НОК) сохранена как отдельный endpoint `POST /gcd-lcm`. Основной функционал проекта — API автосалона.

## Технологии

- Windows 10/11, Visual Studio 2022 (генератор CMake).
- C++17, CMake 3.20+.
- cpp-httplib 0.18.3, nlohmann/json 3.11.3.
- PostgreSQL 16 и библиотека libpq.
- OpenAPI 3.0.3, Swagger UI.

## Сборка на Windows

Откройте PowerShell в каталоге `TRPO-Lab-3-main`. Если CMake не обнаружит PostgreSQL, задайте путь к его установке:

```powershell
$env:CMAKE_PREFIX_PATH = "C:\Program Files\PostgreSQL\16"
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

При первой конфигурации CMake скачает cpp-httplib и nlohmann/json. Для сборки необходимы PostgreSQL Server и development files (заголовок `libpq-fe.h` и библиотека `libpq`). Если PostgreSQL установлен в другом каталоге, измените `CMAKE_PREFIX_PATH`.

## Развёртывание PostgreSQL 16

Выполните команды из каталога проекта:

```powershell
psql -U postgres -d postgres -f sql/00_create_database.sql
psql -U postgres -d autosalon -f sql/01_schema.sql
psql -U postgres -d autosalon -f sql/02_seed.sql
psql -U postgres -d autosalon -f sql/03_auth_tokens.sql
```

Схема создаёт таблицы аккаунтов, автомобилей, комплектаций, заявок и справочники статусов. Расширение `pgcrypto` используется для UUID и bcrypt-хеширования паролей.

### Создание администратора

Создайте администратора со своим паролем. Не коммитьте пароль и не используйте его в публичных материалах:

```powershell
psql -U postgres -d autosalon -v admin_email="admin@autosalon.local" -v admin_password="ВАШ_СЛОЖНЫЙ_ПАРОЛЬ" -v admin_full_name="Администратор" -f sql/04_create_admin.sql
```

### Переменные окружения и запуск

В текущем окне PowerShell задайте строку подключения:

```powershell
$env:DATABASE_URL = "host=localhost port=5432 dbname=autosalon user=postgres password=ВАШ_ПАРОЛЬ"
$env:AUTOSALON_DEV_TOKENS = "1"
.\build\Release\autosalon_server.exe
```

Переменная `AUTOSALON_DEV_TOKENS=1` включает возврат токенов подтверждения email и сброса пароля в JSON-ответе для локальной отладки. Внешняя отправка писем пока не подключена. Не включайте эту переменную на публичном сервере.

## Документация и проверка

- Swagger UI: [http://localhost:8080/swagger](http://localhost:8080/swagger)
- OpenAPI YAML: [http://localhost:8080/openapi.yaml](http://localhost:8080/openapi.yaml)
- Health check: [http://localhost:8080/health](http://localhost:8080/health)

Спецификация: `docs/openapi-autosalon.yaml`.

## Реализованные HTTP-маршруты

| Метод | Путь | Назначение |
|---|---|---|
| GET | `/health` | Проверка сервера и соединения с БД |
| POST | `/api/v1/auth/register` | Регистрация пользователя |
| POST | `/api/v1/auth/confirm-email` | Подтверждение email токеном |
| POST | `/api/v1/auth/login` | Вход |
| POST | `/api/v1/auth/password/forgot` | Создание токена сброса пароля |
| POST | `/api/v1/auth/password/reset` | Смена пароля по токену |
| GET | `/api/v1/vehicles` | Каталог доступных автомобилей |
| GET | `/api/v1/vehicles/{vehicleId}` | Карточка автомобиля |
| POST | `/api/v1/requests` | Создание заявки |
| GET | `/api/v1/requests` | Заявки текущего пользователя |
| GET | `/api/v1/requests/{requestId}` | Просмотр своей заявки или заявки сотрудником |
| GET | `/api/v1/operator/requests` | Очередь оператора |
| PATCH | `/api/v1/operator/requests/{requestId}` | Обработка заявки и смена статуса |
| GET/POST | `/api/v1/admin/vehicles` | Просмотр и добавление автомобилей |
| PATCH | `/api/v1/admin/vehicles/{vehicleId}` | Редактирование автомобиля |
| PATCH | `/api/v1/admin/vehicles/{vehicleId}` | Редактирование автомобиля |
| GET/POST | `/api/v1/admin/trims` | Управление комплектациями |
| GET/POST | `/api/v1/admin/operators` | Управление операторами |
| POST | `/gcd-lcm` | НОД и НОК (вариант 26) |

Успешный ответ обёрнут в `data`; ошибки имеют структуру `error.code`, `error.message`, `error.details`. Заголовок `X-User-Id` содержит UUID аккаунта. Для учебного стенда сервер проверяет UUID и роль по БД; этот механизм не заменяет полноценную сессионную аутентификацию и не должен использоваться как защита публичного сервиса.

## Бизнес-правила заявок

При подтверждении заявки автомобиль атомарно переводится из `AVAILABLE` в `RESERVED`; повторное подтверждение другой заявки на уже зарезервированный автомобиль отклоняется. Завершение покупки переводит автомобиль в `SOLD`; завершение тест-драйва или отмена подтверждённой заявки освобождает автомобиль в `AVAILABLE`.

План ручных проверок и PowerShell-примеры находятся в `docs/manual-tests.md`.

## Ограничения и проверка

- Внешняя отправка писем не реализована. Для локального учебного сценария токены выдаются в ответе при `AUTOSALON_DEV_TOKENS=1`.
- `X-User-Id` — упрощённая схема идентификации по требованиям лабораторной; для публичного размещения необходима полноценная аутентификация.
- После сборки необходимо применить SQL-скрипты, запустить сервер и вручную проверить позитивные и негативные сценарии. Скриншоты и фактические результаты проверки следует добавить в отчёт. Сборка и интеграционные тесты в среде редактирования репозитория не выполнялись.
