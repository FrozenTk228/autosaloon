# Ручная проверка ЛР4 (Windows PowerShell)

Этот документ — план тестирования, а не протокол уже выполненных тестов. Фактические результаты заполняются после запуска на компьютере разработчика.

## 1. Предварительные условия

1. Выполнить SQL-скрипты из README в порядке 00, 01, 02, 03, 04.
2. Настроить DATABASE_URL и AUTOSALON_DEV_TOKENS=1.
3. Запустить autosalon_server.exe.
4. Проверить GET http://localhost:8080/health. Ожидается HTTP 200 и data.status=ok.

## 2. Регистрация, подтверждение email и вход

~~~powershell
$base = "http://localhost:8080"
$register = Invoke-RestMethod -Method Post -Uri "$base/api/v1/auth/register" -ContentType "application/json" -Body (@{
  email = "user1@example.test"
  password = "StrongPassword_123"
  full_name = "Тестовый пользователь"
  phone = "+375291112233"
} | ConvertTo-Json)

$token = $register.data.development_confirmation_token
Invoke-RestMethod -Method Post -Uri "$base/api/v1/auth/confirm-email" -ContentType "application/json" -Body (@{ token = $token } | ConvertTo-Json)

$login = Invoke-RestMethod -Method Post -Uri "$base/api/v1/auth/login" -ContentType "application/json" -Body (@{
  email = "user1@example.test"
  password = "StrongPassword_123"
} | ConvertTo-Json)

$userId = $login.data.id
$headers = @{ "X-User-Id" = $userId }
~~~

Ожидается: регистрация HTTP 201; подтверждение и вход HTTP 200; в ответе входа присутствует UUID аккаунта.

## 3. Каталог и заявка

~~~powershell
$catalog = Invoke-RestMethod -Uri "$base/api/v1/vehicles"
$catalog.data | Format-Table brand, model, year, price, status_code
$vehicleId = $catalog.data[0].id

$request = Invoke-RestMethod -Method Post -Uri "$base/api/v1/requests" -Headers $headers -ContentType "application/json" -Body (@{
  vehicle_id = $vehicleId
  request_type = "TEST_DRIVE"
  contact_phone = "+375291112233"
  comment = "Проверка API"
} | ConvertTo-Json)

Invoke-RestMethod -Uri "$base/api/v1/requests" -Headers $headers
Invoke-RestMethod -Uri "$base/api/v1/requests/$($request.data.id)" -Headers $headers
~~~

Ожидается: каталог возвращает доступные автомобили; создание заявки — HTTP 201; список и карточка заявки доступны её владельцу.

## 4. Проверка ролей и обработки заявки

Войдите администратором, созданным скриптом sql/04_create_admin.sql, получите data.id и используйте его в заголовке X-User-Id. Для проверки роли USER запрос к GET /api/v1/operator/requests должен вернуть HTTP 403.

Для оператора создайте аккаунт через POST /api/v1/admin/operators и войдите под ним. Оператор может получить очередь заявок и менять статусы через PATCH /api/v1/operator/requests/{requestId}.

Проверяемая последовательность:
- NEW → IN_PROGRESS → APPROVED: автомобиль должен перейти из AVAILABLE в RESERVED.
- Для заявки PURCHASE: APPROVED → COMPLETED переводит автомобиль в SOLD.
- Для заявки TEST_DRIVE: APPROVED → COMPLETED возвращает автомобиль в AVAILABLE.
- APPROVED → CANCELLED освобождает зарезервированный автомобиль.
- Повторное подтверждение другой заявки для уже зарезервированного автомобиля должно завершиться HTTP 409 VEHICLE_UNAVAILABLE или INVALID_STATUS_TRANSITION.

## 5. Негативные проверки

| Проверка | Ожидаемый результат |
|---|---|
| Некорректный JSON | 400 VALIDATION_ERROR |
| Вход с неверным паролем | 401 INVALID_CREDENTIALS |
| Запрос защищённого ресурса без X-User-Id | 401 UNAUTHORIZED |
| Пользователь USER вызывает маршрут оператора | 403 FORBIDDEN |
| Несуществующий UUID автомобиля | 404 VEHICLE_NOT_FOUND |
| Подтверждение недоступного автомобиля | 409 |
| Более 120 запросов за минуту с одного ключа клиента | 429 TOO_MANY_REQUESTS |

## 6. Протокол результатов для отчёта

Для каждого сценария зафиксировать:
- дату и время проверки;
- фактический HTTP-код;
- фактическое тело ответа;
- результат: пройден / не пройден;
- скриншот Swagger UI или PowerShell.

Не указывать тест как пройденный, пока он не выполнен на целевой машине.
