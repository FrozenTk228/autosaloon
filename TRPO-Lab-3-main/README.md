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
