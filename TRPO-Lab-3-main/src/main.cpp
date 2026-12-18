#include <httplib.h>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <iostream>
#include <limits>
#include <string>

using json = nlohmann::json;

static std::uint64_t gcd_euclid(std::uint64_t a, std::uint64_t b) {
    while (b != 0) {
        const std::uint64_t remainder = a % b;
        a = b;
        b = remainder;
    }
    return a;
}

static bool read_positive_uint64(const json& value, std::uint64_t& result) {
    if (value.is_number_unsigned()) {
        result = value.get<std::uint64_t>();
        return result > 0;
    }
    if (value.is_number_integer()) {
        const auto signed_value = value.get<std::int64_t>();
        if (signed_value <= 0) return false;
        result = static_cast<std::uint64_t>(signed_value);
        return true;
    }
    return false;
}

int main() {
    httplib::Server server;

    const std::string openapi_spec = R"(openapi: 3.0.3
info:
  title: GCD and LCM API
  version: 1.0.0
  description: Endpoint для вычисления НОД и НОК (вариант 26).
servers:
  - url: http://localhost:8080
paths:
  /gcd-lcm:
    post:
      summary: Вычислить НОД и НОК двух натуральных чисел
      requestBody:
        required: true
        content:
          application/json:
            schema:
              type: object
              required: [A, B]
              properties:
                A: { type: integer, format: int64, minimum: 1 }
                B: { type: integer, format: int64, minimum: 1 }
            example: { A: 24, B: 18 }
      responses:
        "200":
          description: Результаты вычисления
          content:
            application/json:
              example: { A: 24, B: 18, gcd: 6, lcm: 72 }
        "400":
          description: Некорректные данные или переполнение результата
          content:
            application/json:
              example: { error: "Некорректные входные данные" }
  /health:
    get:
      summary: Проверка доступности сервера
      responses:
        "200":
          description: Сервер работает
)";

    server.Get("/openapi.yaml", [&openapi_spec](const httplib::Request&, httplib::Response& res) {
        res.set_content(openapi_spec, "text/yaml; charset=utf-8");
    });

    server.Get("/swagger", [](const httplib::Request&, httplib::Response& res) {
        const std::string page = R"HTML(<!DOCTYPE html>
<html lang="ru"><head><meta charset="UTF-8"><title>Swagger UI</title>
<link rel="stylesheet" href="https://unpkg.com/swagger-ui-dist@5/swagger-ui.css"></head>
<body><div id="swagger-ui"></div>
<script src="https://unpkg.com/swagger-ui-dist@5/swagger-ui-bundle.js"></script>
<script>window.onload = () => SwaggerUIBundle({url: "/openapi.yaml", dom_id: "#swagger-ui"});</script>
</body></html>)HTML";
        res.set_content(page, "text/html; charset=utf-8");
    });

    server.Get("/health", [](const httplib::Request&, httplib::Response& res) {
        res.set_content(R"({"status":"ok"})", "application/json; charset=utf-8");
    });

    server.Post("/gcd-lcm", [](const httplib::Request& req, httplib::Response& res) {
        json input;
        try {
            input = json::parse(req.body);
        } catch (const json::parse_error&) {
            res.status = 400;
            res.set_content(R"({"error":"Некорректный JSON"})", "application/json; charset=utf-8");
            return;
        }

        if (!input.is_object() || !input.contains("A") || !input.contains("B")) {
            res.status = 400;
            res.set_content(R"({"error":"Требуются поля A и B"})", "application/json; charset=utf-8");
            return;
        }

        std::uint64_t a = 0, b = 0;
        if (!read_positive_uint64(input["A"], a) ||
            !read_positive_uint64(input["B"], b)) {
            res.status = 400;
            res.set_content(
                R"({"error":"A и B должны быть положительными целыми числами"})",
                "application/json; charset=utf-8");
            return;
        }

        const std::uint64_t gcd = gcd_euclid(a, b);
        const std::uint64_t reduced_a = a / gcd;
        if (reduced_a > std::numeric_limits<std::uint64_t>::max() / b) {
            res.status = 400;
            res.set_content(
                R"({"error":"Результат НОК превышает допустимый диапазон"})",
                "application/json; charset=utf-8");
            return;
        }

        const std::uint64_t lcm = reduced_a * b;
        json output = {
            {"A", a},
            {"B", b},
            {"gcd", gcd},
            {"lcm", lcm}
        };
        res.status = 200;
        res.set_content(output.dump(4), "application/json; charset=utf-8");
    });

    std::cout << "Server is running at http://localhost:8080\n";
    std::cout << "Swagger UI: http://localhost:8080/swagger\n";
    if (!server.listen("0.0.0.0", 8080)) {
        std::cerr << "Failed to start server on port 8080\n";
        return 1;
    }
    return 0;
}
