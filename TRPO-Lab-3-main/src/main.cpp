#include <httplib.h>
#include <nlohmann/json.hpp>
#include <libpq-fe.h>
#include "middleware.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstdint>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <chrono>
#include <iostream>
#include <fstream>
#include <sstream>
#include <memory>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

using json = nlohmann::json;

namespace {

struct PgResult {
    PGresult* value = nullptr;
    PgResult() = default;
    explicit PgResult(PGresult* result) : value(result) {}
    ~PgResult() { if (value) PQclear(value); }
    PgResult(const PgResult&) = delete;
    PgResult& operator=(const PgResult&) = delete;
    PgResult(PgResult&& other) noexcept : value(other.value) { other.value = nullptr; }
    bool ok() const {
        if (!value) return false;
        const auto status = PQresultStatus(value);
        return status == PGRES_TUPLES_OK || status == PGRES_COMMAND_OK;
    }
    int rows() const { return value ? PQntuples(value) : 0; }
    std::string get(int row, int col) const {
        if (!value || PQgetisnull(value, row, col)) return {};
        return PQgetvalue(value, row, col);
    }
};

class Database {
public:
    Database() {
        const char* url = std::getenv("DATABASE_URL");
        connection_ = PQconnectdb(url ? url : "");
        if (!connection_ || PQstatus(connection_) != CONNECTION_OK) {
            error_ = connection_ ? PQerrorMessage(connection_) : "Не удалось создать подключение PostgreSQL";
        }
    }
    ~Database() { if (connection_) PQfinish(connection_); }
    bool connected() const { return connection_ && PQstatus(connection_) == CONNECTION_OK; }
    const std::string& error() const { return error_; }

    PgResult query(const std::string& sql, const std::vector<std::string>& params = {}) {
        if (!connected()) return {};
        std::vector<const char*> values;
        values.reserve(params.size());
        for (const auto& p : params) values.push_back(p.c_str());
        return PgResult(PQexecParams(connection_, sql.c_str(),
            static_cast<int>(values.size()), nullptr,
            values.empty() ? nullptr : values.data(), nullptr, nullptr, 0));
    }
private:
    PGconn* connection_ = nullptr;
    std::string error_;
};

void success(httplib::Response& res, const json& data, int status = 200) {
    res.status = status;
    res.set_content(json{{"data", data}}.dump(), "application/json; charset=utf-8");
}

void failure(httplib::Response& res, int status, const std::string& code,
             const std::string& message, const json& details = json::array()) {
    res.status = status;
    res.set_content(json{{"error", {{"code", code}, {"message", message}, {"details", details}}}}.dump(),
                    "application/json; charset=utf-8");
}

bool parse_body(const httplib::Request& req, httplib::Response& res, json& body) {
    try {
        body = json::parse(req.body);
        if (!body.is_object()) throw std::runtime_error("JSON root must be an object");
        return true;
    } catch (...) {
        failure(res, 400, "VALIDATION_ERROR", "Тело запроса должно быть корректным JSON-объектом");
        return false;
    }
}

std::string make_token() {
    static constexpr char alphabet[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    thread_local std::mt19937_64 generator(std::random_device{}());
    std::uniform_int_distribution<std::size_t> distribution(0, sizeof(alphabet) - 2);
    std::string token;
    for (int i = 0; i < 48; ++i) token += alphabet[distribution(generator)];
    return token;
}

bool dev_tokens_enabled() {
    const char* value = std::getenv("AUTOSALON_DEV_TOKENS");
    return value && std::string(value) == "1";
}

json account_json(const PgResult& r, int row = 0) {
    return {
        {"id", r.get(row, 0)}, {"email", r.get(row, 1)},
        {"full_name", r.get(row, 2)}, {"phone", r.get(row, 3)},
        {"role", r.get(row, 4)}, {"email_confirmed", r.get(row, 5) == "t"}
    };
}

struct AuthContext {
    std::string id;
    std::string role;
    bool valid = false;
};

AuthContext get_account(Database& db, const httplib::Request& req) {
    if (!req.has_header("X-User-Id")) return {};
    const auto id = req.get_header_value("X-User-Id");
    auto r = db.query("SELECT id::text, role FROM accounts WHERE id=$1::uuid AND email_confirmed=TRUE AND is_blocked=FALSE AND is_logged_in=TRUE", {id});
    if (!r.ok() || r.rows() != 1) return {};
    return {r.get(0, 0), r.get(0, 1), true};
}

bool require_auth(const AuthContext& auth, httplib::Response& res) {
    if (!auth.valid) {
        failure(res, 401, "UNAUTHORIZED", "Требуется подтверждённый вход в аккаунт");
        return false;
    }
    return true;
}

bool require_role(const AuthContext& auth, httplib::Response& res,
                  const std::vector<std::string>& roles) {
    autosalon::AccountContext context{auth.id, auth.role, auth.valid, false};
    const std::unordered_set<std::string> allowed(roles.begin(), roles.end());
    return autosalon::require_role(context, allowed, res);
}

json vehicle_json(const PgResult& r, int i) {
    return {
        {"id", r.get(i, 0)}, {"brand", r.get(i, 1)}, {"model", r.get(i, 2)},
        {"year", std::stoi(r.get(i, 3))}, {"price", r.get(i, 4)},
        {"body_type", r.get(i, 5)}, {"transmission", r.get(i, 6)},
        {"trim_id", r.get(i, 7)}, {"trim_name", r.get(i, 8)},
        {"status_code", r.get(i, 9)}
    };
}

const std::string vehicle_select =
    "SELECT v.id::text,v.brand,v.model,v.year::text,v.price::text,v.body_type,"
    "v.transmission,v.trim_id::text,t.name,v.status_code "
    "FROM vehicles v JOIN trim_levels t ON t.id=v.trim_id ";

} // namespace

int main() {
    Database db;
    httplib::Server server;

    autosalon::RateLimiter rate_limiter(120, std::chrono::seconds(60));
    server.set_pre_routing_handler([&](const httplib::Request& req, httplib::Response& res) {
        const std::string key = req.remote_addr + ":" +
            (req.has_header("X-User-Id") ? req.get_header_value("X-User-Id") : "guest");
        if (!rate_limiter.allow(key)) {
            res.set_header("Retry-After", "60");
            autosalon::set_error(res, 429, "TOO_MANY_REQUESTS",
                                 "Превышен лимит запросов; повторите попытку позже");
            return httplib::Server::HandlerResponse::Handled;
        }
        return httplib::Server::HandlerResponse::Unhandled;
    });

    server.Get("/", [](const httplib::Request&, httplib::Response& res) {
        std::ifstream file("web/index.html", std::ios::binary);
        if (!file) {
            failure(res, 404, "WEB_NOT_FOUND", "Файл web/index.html не найден; запустите сервер из каталога проекта");
            return;
        }
        std::ostringstream content;
        content << file.rdbuf();
        res.set_content(content.str(), "text/html; charset=utf-8");
    });

    server.Get("/openapi.yaml", [](const httplib::Request&, httplib::Response& res) {
        std::ifstream file("docs/openapi-autosalon.yaml", std::ios::binary);
        if (!file) { failure(res, 404, "SPEC_NOT_FOUND", "Файл OpenAPI не найден; запустите сервер из каталога проекта"); return; }
        std::ostringstream content; content << file.rdbuf();
        res.set_content(content.str(), "text/yaml; charset=utf-8");
    });

    server.Get("/swagger", [](const httplib::Request&, httplib::Response& res) {
        const std::string page = R"HTML(<!DOCTYPE html>
<html lang="ru"><head><meta charset="UTF-8"><title>AutoSalon API — Swagger UI</title>
<link rel="stylesheet" href="https://unpkg.com/swagger-ui-dist@5/swagger-ui.css"></head>
<body><div id="swagger-ui"></div>
<script src="https://unpkg.com/swagger-ui-dist@5/swagger-ui-bundle.js"></script>
<script>window.onload=()=>SwaggerUIBundle({url:"/openapi.yaml",dom_id:"#swagger-ui"});</script>
</body></html>)HTML";
        res.set_content(page, "text/html; charset=utf-8");
    });

    server.Get("/health", [&](const httplib::Request&, httplib::Response& res) {
        if (!db.connected()) {
            failure(res, 503, "DATABASE_UNAVAILABLE", "Нет подключения к PostgreSQL");
            return;
        }
        success(res, {{"status", "ok"}, {"database", "connected"}});
    });

    server.Post("/api/v1/auth/register", [&](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!parse_body(req, res, body)) return;
        for (const auto* field : {"email", "password", "full_name", "phone"}) {
            if (!body.contains(field) || !body[field].is_string() || body[field].get<std::string>().empty()) {
                failure(res, 400, "VALIDATION_ERROR", std::string("Обязательное поле: ") + field);
                return;
            }
        }
        const auto email = body["email"].get<std::string>();
        const auto password = body["password"].get<std::string>();
        if (email.size() > 254 || password.size() < 8 || password.size() > 200) {
            failure(res, 400, "VALIDATION_ERROR", "Проверьте длину email и пароля (не менее 8 символов)");
            return;
        }
        const auto token = make_token();
        auto r = db.query(
            "WITH a AS (INSERT INTO accounts(email,password_hash,full_name,phone,role) "
            "VALUES(lower($1),crypt($2,gen_salt('bf')), $3,$4,'USER') "
            "RETURNING id,email,full_name,phone,role,email_confirmed), "
            "t AS (INSERT INTO auth_tokens(account_id,token_hash,token_type,expires_at) "
            "SELECT id,encode(digest($5,'sha256'),'hex'),'CONFIRM',now()+interval '24 hours' FROM a) "
            "SELECT id::text,email,full_name,phone,role,email_confirmed FROM a",
            {email, password, body["full_name"].get<std::string>(), body["phone"].get<std::string>(), token});
        if (!r.ok()) {
            failure(res, 409, "EMAIL_ALREADY_EXISTS", "Не удалось зарегистрировать аккаунт: проверьте, не занят ли email");
            return;
        }
        auto account = account_json(r);
        if (dev_tokens_enabled()) account["development_confirmation_token"] = token;
        success(res, account, 201);
    });

    server.Post("/api/v1/auth/confirm-email", [&](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!parse_body(req, res, body)) return;
        if (!body.contains("token") || !body["token"].is_string()) {
            failure(res, 400, "VALIDATION_ERROR", "Требуется token"); return;
        }
        auto r = db.query(
            "WITH used AS (UPDATE auth_tokens SET used_at=now() WHERE token_hash=encode(digest($1,'sha256'), 'hex') "
            "AND token_type='CONFIRM' AND used_at IS NULL AND expires_at>now() RETURNING account_id) "
            "UPDATE accounts SET email_confirmed=TRUE FROM used WHERE accounts.id=used.account_id "
            "RETURNING accounts.id::text",
            {body["token"].get<std::string>()});
        if (!r.ok() || r.rows() == 0) {
            failure(res, 400, "VALIDATION_ERROR", "Токен подтверждения недействителен или истёк"); return;
        }
        success(res, {{"message", "Email подтверждён"}});
    });

    server.Post("/api/v1/auth/login", [&](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!parse_body(req, res, body)) return;
        if (!body.contains("email") || !body.contains("password") ||
            !body["email"].is_string() || !body["password"].is_string()) {
            failure(res, 400, "VALIDATION_ERROR", "Требуются email и password"); return;
        }
        auto r = db.query(
            "UPDATE accounts SET is_logged_in=TRUE WHERE id=("
            "SELECT id FROM accounts WHERE email=lower($1) AND password_hash=crypt($2,password_hash) "
            "AND is_blocked=FALSE AND email_confirmed=TRUE) "
            "RETURNING id::text,email,full_name,phone,role,email_confirmed",
            {body["email"].get<std::string>(), body["password"].get<std::string>()});
        if (!r.ok() || r.rows() == 0) {
            failure(res, 401, "INVALID_CREDENTIALS", "Неверные учётные данные, email не подтверждён или аккаунт заблокирован"); return;
        }
        success(res, account_json(r));
    });

    server.Post("/api/v1/auth/logout", [&](const httplib::Request& req, httplib::Response& res) {
        if (!req.has_header("X-User-Id")) {
            failure(res, 401, "UNAUTHORIZED", "Требуется X-User-Id"); return;
        }
        auto r=db.query("UPDATE accounts SET is_logged_in=FALSE WHERE id=$1::uuid AND is_logged_in=TRUE RETURNING id",
                        {req.get_header_value("X-User-Id")});
        if(!r.ok()||r.rows()==0) { failure(res,401,"UNAUTHORIZED","Аккаунт не найден или уже вышел"); return; }
        success(res,{{"message","Выход выполнен"}});
    });

    server.Post("/api/v1/auth/password/forgot", [&](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!parse_body(req, res, body)) return;
        if (!body.contains("email") || !body["email"].is_string()) {
            failure(res, 400, "VALIDATION_ERROR", "Требуется email"); return;
        }
        const auto token = make_token();
        auto r = db.query(
            "INSERT INTO auth_tokens(account_id,token_hash,token_type,expires_at) "
            "SELECT id,encode(digest($2,'sha256'),'hex'),'RESET',now()+interval '30 minutes' "
            "FROM accounts WHERE email=lower($1) AND email_confirmed=TRUE",
            {body["email"].get<std::string>(), token});
        json data = {{"message", "Если аккаунт существует, инструкции по восстановлению будут отправлены"}};
        const std::string inserted = r.ok() ? PQcmdTuples(r.value) : "0";
        if (dev_tokens_enabled() && inserted != "0")
            data["development_reset_token"] = token;
        success(res, data);
    });

    server.Post("/api/v1/auth/password/reset", [&](const httplib::Request& req, httplib::Response& res) {
        json body;
        if (!parse_body(req, res, body)) return;
        if (!body.contains("token") || !body.contains("new_password") ||
            !body["token"].is_string() || !body["new_password"].is_string() ||
            body["new_password"].get<std::string>().size() < 8) {
            failure(res, 400, "VALIDATION_ERROR", "Требуются token и новый пароль длиной не менее 8 символов"); return;
        }
        auto r = db.query(
            "WITH used AS (UPDATE auth_tokens SET used_at=now() WHERE token_hash=encode(digest($1,'sha256'),'hex') "
            "AND token_type='RESET' AND used_at IS NULL AND expires_at>now() RETURNING account_id) "
            "UPDATE accounts SET password_hash=crypt($2,gen_salt('bf')) FROM used "
            "WHERE accounts.id=used.account_id RETURNING accounts.id::text",
            {body["token"].get<std::string>(), body["new_password"].get<std::string>()});
        if (!r.ok() || r.rows() == 0) {
            failure(res, 400, "VALIDATION_ERROR", "Токен восстановления недействителен или истёк"); return;
        }
        success(res, {{"message", "Пароль изменён"}});
    });

    server.Get("/api/v1/vehicles", [&](const httplib::Request& req, httplib::Response& res) {
        std::string sql = vehicle_select + "WHERE v.status_code='AVAILABLE' ";
        std::vector<std::string> params;
        if (req.has_param("brand")) { params.push_back("%" + req.get_param_value("brand") + "%"); sql += "AND v.brand ILIKE $" + std::to_string(params.size()) + " "; }
        if (req.has_param("body_type")) { params.push_back(req.get_param_value("body_type")); sql += "AND v.body_type=$" + std::to_string(params.size()) + " "; }
        if (req.has_param("transmission")) { params.push_back(req.get_param_value("transmission")); sql += "AND v.transmission=$" + std::to_string(params.size()) + " "; }
        sql += "ORDER BY v.created_at DESC LIMIT 100";
        auto r = db.query(sql, params);
        if (!r.ok()) { failure(res, 500, "INTERNAL_ERROR", "Не удалось получить каталог"); return; }
        json items = json::array();
        for (int i = 0; i < r.rows(); ++i) items.push_back(vehicle_json(r, i));
        success(res, items);
    });

    server.Get(R"(/api/v1/vehicles/([0-9a-fA-F-]{36}))", [&](const httplib::Request& req, httplib::Response& res) {
        auto r = db.query(vehicle_select + "WHERE v.id=$1::uuid", {req.matches[1]});
        if (!r.ok() || r.rows() == 0) { failure(res, 404, "VEHICLE_NOT_FOUND", "Автомобиль не найден"); return; }
        success(res, vehicle_json(r, 0));
    });

    server.Post("/api/v1/requests", [&](const httplib::Request& req, httplib::Response& res) {
        const auto auth = get_account(db, req);
        if (!require_auth(auth, res)) return;
        json body;
        if (!parse_body(req, res, body)) return;
        if (!body.contains("vehicle_id") || !body.contains("request_type") ||
            !body.contains("contact_phone") || !body["vehicle_id"].is_string() ||
            !body["request_type"].is_string() || !body["contact_phone"].is_string()) {
            failure(res, 400, "VALIDATION_ERROR", "Требуются vehicle_id, request_type и contact_phone"); return;
        }
        const auto type = body["request_type"].get<std::string>();
        if (type != "PURCHASE" && type != "TEST_DRIVE") {
            failure(res, 400, "VALIDATION_ERROR", "request_type должен быть PURCHASE или TEST_DRIVE"); return;
        }
        const auto comment = body.value("comment", std::string{});
        auto r = db.query(
            "WITH v AS (SELECT id FROM vehicles WHERE id=$1::uuid AND status_code='AVAILABLE' FOR UPDATE), "
            "i AS (INSERT INTO requests(vehicle_id,client_id,request_type,contact_phone,comment) "
            "SELECT id,$2::uuid,$3,$4,$5 FROM v RETURNING id::text,vehicle_id::text,client_id::text,"
            "request_type,status_code,contact_phone,comment,created_at::text) SELECT * FROM i",
            {body["vehicle_id"].get<std::string>(), auth.id, type,
             body["contact_phone"].get<std::string>(), comment});
        if (!r.ok() || r.rows() == 0) { failure(res, 409, "VEHICLE_UNAVAILABLE", "Автомобиль недоступен или не найден"); return; }
        success(res, {{"id",r.get(0,0)},{"vehicle_id",r.get(0,1)},{"client_id",r.get(0,2)},
                      {"request_type",r.get(0,3)},{"status_code",r.get(0,4)},
                      {"contact_phone",r.get(0,5)},{"comment",r.get(0,6)},
                      {"created_at",r.get(0,7)}}, 201);
    });

    server.Get("/api/v1/requests", [&](const httplib::Request& req, httplib::Response& res) {
        const auto auth = get_account(db, req);
        if (!require_auth(auth, res)) return;
        auto r = db.query(
            "SELECT id::text,vehicle_id::text,client_id::text,operator_id::text,request_type,"
            "status_code,contact_phone,COALESCE(comment,''),created_at::text,updated_at::text "
            "FROM requests WHERE client_id=$1::uuid ORDER BY created_at DESC", {auth.id});
        if (!r.ok()) { failure(res, 500, "INTERNAL_ERROR", "Не удалось получить заявки"); return; }
        json items = json::array();
        for (int i=0;i<r.rows();++i) items.push_back({
            {"id",r.get(i,0)},{"vehicle_id",r.get(i,1)},{"client_id",r.get(i,2)},
            {"operator_id",r.get(i,3)},{"request_type",r.get(i,4)},{"status_code",r.get(i,5)},
            {"contact_phone",r.get(i,6)},{"comment",r.get(i,7)},
            {"created_at",r.get(i,8)},{"updated_at",r.get(i,9)}});
        success(res, items);
    });

    server.Get(R"(/api/v1/requests/([0-9a-fA-F-]{36}))", [&](const httplib::Request& req, httplib::Response& res) {
        const auto auth=get_account(db,req);
        if(!require_auth(auth,res)) return;
        auto r=db.query(
            "SELECT id::text,vehicle_id::text,client_id::text,operator_id::text,request_type,"
            "status_code,contact_phone,COALESCE(comment,''),created_at::text,updated_at::text "
            "FROM requests WHERE id=$1::uuid",
            {req.matches[1]});
        if(!r.ok()||r.rows()==0) { failure(res,404,"REQUEST_NOT_FOUND","Заявка не найдена"); return; }
        const bool is_owner=r.get(0,2)==auth.id;
        const bool is_staff=(auth.role=="OPERATOR"||auth.role=="ADMIN");
        if(!is_owner&&!is_staff) { failure(res,403,"FORBIDDEN","Нет доступа к этой заявке"); return; }
        success(res,{{"id",r.get(0,0)},{"vehicle_id",r.get(0,1)},{"client_id",r.get(0,2)},
            {"operator_id",r.get(0,3)},{"request_type",r.get(0,4)},{"status_code",r.get(0,5)},
            {"contact_phone",r.get(0,6)},{"comment",r.get(0,7)},
            {"created_at",r.get(0,8)},{"updated_at",r.get(0,9)}});
    });

    server.Get("/api/v1/operator/requests", [&](const httplib::Request& req, httplib::Response& res) {
        const auto auth = get_account(db, req);
        if (!require_role(auth, res, {"OPERATOR","ADMIN"})) return;
        auto r = db.query(
            "SELECT id::text,vehicle_id::text,client_id::text,operator_id::text,request_type,"
            "status_code,contact_phone,COALESCE(comment,''),created_at::text,updated_at::text "
            "FROM requests ORDER BY created_at");
        if (!r.ok()) { failure(res, 500, "INTERNAL_ERROR", "Не удалось получить очередь заявок"); return; }
        json items = json::array();
        for (int i=0;i<r.rows();++i) items.push_back({
            {"id",r.get(i,0)},{"vehicle_id",r.get(i,1)},{"client_id",r.get(i,2)},
            {"operator_id",r.get(i,3)},{"request_type",r.get(i,4)},{"status_code",r.get(i,5)},
            {"contact_phone",r.get(i,6)},{"comment",r.get(i,7)},
            {"created_at",r.get(i,8)},{"updated_at",r.get(i,9)}});
        success(res, items);
    });

    server.Patch(R"(/api/v1/operator/requests/([0-9a-fA-F-]{36}))", [&](const httplib::Request& req, httplib::Response& res) {
        const auto auth = get_account(db, req);
        if (!require_role(auth, res, {"OPERATOR","ADMIN"})) return;
        json body;
        if (!parse_body(req, res, body)) return;
        const std::string status = body.value("status_code", std::string{});
        const std::string phone = body.value("contact_phone", std::string{});
        const std::string comment = body.value("comment", std::string{});
        if (status.empty() && phone.empty() && comment.empty()) {
            failure(res, 400, "VALIDATION_ERROR", "Укажите status_code, contact_phone или comment"); return;
        }
        if (!status.empty() && status != "IN_PROGRESS" && status != "APPROVED" &&
            status != "REJECTED" && status != "COMPLETED" && status != "CANCELLED") {
            failure(res, 400, "VALIDATION_ERROR", "Недопустимое значение status_code"); return;
        }
        auto r = db.query(
            "WITH target AS (SELECT id,vehicle_id,request_type,status_code AS old_status "
            "FROM requests WHERE id=$1::uuid FOR UPDATE), "
            "vehicle_change AS (UPDATE vehicles v SET status_code=CASE "
            "WHEN $2='APPROVED' THEN 'RESERVED' "
            "WHEN $2='COMPLETED' AND t.request_type='PURCHASE' THEN 'SOLD' "
            "WHEN $2='COMPLETED' AND t.request_type='TEST_DRIVE' THEN 'AVAILABLE' "
            "WHEN $2='CANCELLED' THEN 'AVAILABLE' END "
            "FROM target t WHERE v.id=t.vehicle_id AND "
            "(( $2='APPROVED' AND t.old_status IN ('NEW','IN_PROGRESS') AND v.status_code='AVAILABLE') "
            "OR ($2='COMPLETED' AND t.old_status='APPROVED' AND v.status_code='RESERVED') "
            "OR ($2='CANCELLED' AND t.old_status='APPROVED' AND v.status_code='RESERVED')) "
            "RETURNING v.id), "
            "updated AS (UPDATE requests q SET "
            "status_code=COALESCE(NULLIF($2,''),q.status_code), "
            "contact_phone=COALESCE(NULLIF($3,''),q.contact_phone), "
            "comment=CASE WHEN $4='' THEN q.comment ELSE $4 END, "
            "operator_id=$5::uuid "
            "FROM target t WHERE q.id=t.id AND "
            "($2='' OR ($2='IN_PROGRESS' AND t.old_status='NEW') "
            "OR ($2='APPROVED' AND t.old_status IN ('NEW','IN_PROGRESS')) "
            "OR ($2 IN ('REJECTED','CANCELLED') AND t.old_status IN ('NEW','IN_PROGRESS','APPROVED')) "
            "OR ($2='COMPLETED' AND t.old_status='APPROVED')) "
            "AND (NOT (($2='APPROVED' AND t.old_status IN ('NEW','IN_PROGRESS')) "
            "OR ($2='COMPLETED' AND t.old_status='APPROVED') "
            "OR ($2='CANCELLED' AND t.old_status='APPROVED')) "
            "OR EXISTS (SELECT 1 FROM vehicle_change)) "
            "RETURNING q.id::text,q.vehicle_id::text,q.client_id::text,q.operator_id::text,"
            "q.request_type,q.status_code,q.contact_phone,COALESCE(q.comment,''),q.created_at::text,q.updated_at::text) "
            "SELECT * FROM updated",
            {req.matches[1], status, phone, comment, auth.id});
        if (!r.ok() || r.rows() == 0) {
            failure(res, 409, "INVALID_STATUS_TRANSITION",
                    "Переход статуса недопустим, заявка отсутствует или автомобиль уже недоступен");
            return;
        }
        success(res, {{"id",r.get(0,0)},{"vehicle_id",r.get(0,1)},{"client_id",r.get(0,2)},
                      {"operator_id",r.get(0,3)},{"request_type",r.get(0,4)},
                      {"status_code",r.get(0,5)},{"contact_phone",r.get(0,6)},
                      {"comment",r.get(0,7)},{"created_at",r.get(0,8)},{"updated_at",r.get(0,9)}});
    });

    server.Get("/api/v1/admin/vehicles", [&](const httplib::Request& req, httplib::Response& res) {
        const auto auth = get_account(db, req);
        if (!require_role(auth, res, {"ADMIN"})) return;
        auto r = db.query(vehicle_select + "ORDER BY v.created_at DESC");
        if (!r.ok()) { failure(res,500,"INTERNAL_ERROR","Не удалось получить автомобили"); return; }
        json items=json::array();
        for(int i=0;i<r.rows();++i) items.push_back(vehicle_json(r,i));
        success(res,items);
    });

    server.Post("/api/v1/admin/vehicles", [&](const httplib::Request& req, httplib::Response& res) {
        const auto auth=get_account(db,req);
        if(!require_role(auth,res,{"ADMIN"})) return;
        json body;
        if(!parse_body(req,res,body)) return;
        for(const auto* key:{"brand","model","year","price","body_type","transmission","trim_id"}) {
            if(!body.contains(key)) { failure(res,400,"VALIDATION_ERROR",std::string("Отсутствует поле ")+key); return; }
        }
        auto r=db.query(
            "INSERT INTO vehicles(brand,model,year,price,body_type,transmission,trim_id,status_code) "
            "VALUES($1,$2,$3::smallint,$4::numeric,$5,$6,$7::uuid,'AVAILABLE') RETURNING id::text",
            {body["brand"].get<std::string>(),body["model"].get<std::string>(),
             std::to_string(body["year"].get<int>()),body["price"].is_string()?body["price"].get<std::string>():body["price"].dump(),
             body["body_type"].get<std::string>(),body["transmission"].get<std::string>(),body["trim_id"].get<std::string>()});
        if(!r.ok()||r.rows()==0) { failure(res,400,"VALIDATION_ERROR","Не удалось добавить автомобиль: проверьте поля и комплектацию"); return; }
        auto created=db.query(vehicle_select+"WHERE v.id=$1::uuid",{r.get(0,0)});
        if(!created.ok()||created.rows()==0) { failure(res,500,"INTERNAL_ERROR","Автомобиль создан, но не удалось прочитать запись"); return; }
        success(res,vehicle_json(created,0),201);
    });

    server.Patch(R"(/api/v1/admin/vehicles/([0-9a-fA-F-]{36}))", [&](const httplib::Request& req, httplib::Response& res) {
        const auto auth=get_account(db,req);
        if(!require_role(auth,res,{"ADMIN"})) return;
        json body;
        if(!parse_body(req,res,body)) return;
        const std::string brand=body.value("brand",std::string{});
        const std::string model=body.value("model",std::string{});
        const std::string price=body.contains("price")?(body["price"].is_string()?body["price"].get<std::string>():body["price"].dump()):"";
        const std::string status=body.value("status_code",std::string{});
        auto r=db.query(
            "UPDATE vehicles SET brand=COALESCE(NULLIF($2,''),brand),"
            "model=COALESCE(NULLIF($3,''),model),"
            "price=CASE WHEN $4='' THEN price ELSE $4::numeric END,"
            "status_code=COALESCE(NULLIF($5,''),status_code) "
            "WHERE id=$1::uuid RETURNING id::text",
            {req.matches[1],brand,model,price,status});
        if(!r.ok()||r.rows()==0) { failure(res,404,"VEHICLE_NOT_FOUND","Автомобиль не найден или данные некорректны"); return; }
        auto updated=db.query(vehicle_select+"WHERE v.id=$1::uuid",{r.get(0,0)});
        if(!updated.ok()||updated.rows()==0) { failure(res,500,"INTERNAL_ERROR","Не удалось прочитать обновлённый автомобиль"); return; }
        success(res,vehicle_json(updated,0));
    });

    server.Get("/api/v1/admin/trims", [&](const httplib::Request& req, httplib::Response& res) {
        const auto auth=get_account(db,req);
        if(!require_role(auth,res,{"ADMIN"})) return;
        auto r=db.query("SELECT id::text,name,COALESCE(description,''),features::text FROM trim_levels ORDER BY name");
        if(!r.ok()) { failure(res,500,"INTERNAL_ERROR","Не удалось получить комплектации"); return; }
        json items=json::array();
        for(int i=0;i<r.rows();++i) {
            json features=json::array();
            try { features=json::parse(r.get(i,3)); } catch(...) {}
            items.push_back({{"id",r.get(i,0)},{"name",r.get(i,1)},{"description",r.get(i,2)},{"features",features}});
        }
        success(res,items);
    });

    server.Post("/api/v1/admin/trims", [&](const httplib::Request& req, httplib::Response& res) {
        const auto auth=get_account(db,req);
        if(!require_role(auth,res,{"ADMIN"})) return;
        json body;
        if(!parse_body(req,res,body)) return;
        if(!body.contains("name")||!body["name"].is_string()) { failure(res,400,"VALIDATION_ERROR","Требуется name"); return; }
        json features=body.value("features",json::array());
        if(!features.is_array()) { failure(res,400,"VALIDATION_ERROR","features должен быть массивом"); return; }
        auto r=db.query(
            "INSERT INTO trim_levels(name,description,features) VALUES($1,$2,$3::jsonb) "
            "RETURNING id::text,name,COALESCE(description,''),features::text",
            {body["name"].get<std::string>(),body.value("description",std::string{}),features.dump()});
        if(!r.ok()||r.rows()==0) { failure(res,409,"TRIM_ALREADY_EXISTS","Не удалось создать комплектацию"); return; }
        json stored=json::parse(r.get(0,3));
        success(res,{{"id",r.get(0,0)},{"name",r.get(0,1)},{"description",r.get(0,2)},{"features",stored}},201);
    });

    server.Get("/api/v1/admin/operators", [&](const httplib::Request& req, httplib::Response& res) {
        const auto auth=get_account(db,req);
        if(!require_role(auth,res,{"ADMIN"})) return;
        auto r=db.query("SELECT id::text,email,full_name,phone,role,email_confirmed FROM accounts WHERE role='OPERATOR' ORDER BY full_name");
        if(!r.ok()) { failure(res,500,"INTERNAL_ERROR","Не удалось получить операторов"); return; }
        json items=json::array();
        for(int i=0;i<r.rows();++i) items.push_back(account_json(r,i));
        success(res,items);
    });

    server.Post("/api/v1/admin/operators", [&](const httplib::Request& req, httplib::Response& res) {
        const auto auth=get_account(db,req);
        if(!require_role(auth,res,{"ADMIN"})) return;
        json body;
        if(!parse_body(req,res,body)) return;
        if(!body.contains("email")||!body.contains("full_name")||!body.contains("password")||
           !body["email"].is_string()||!body["full_name"].is_string()||!body["password"].is_string()||
           body["password"].get<std::string>().size()<12) {
            failure(res,400,"VALIDATION_ERROR","Требуются email, full_name и пароль не короче 12 символов"); return;
        }
        auto r=db.query(
            "INSERT INTO accounts(email,password_hash,full_name,phone,role,email_confirmed) "
            "VALUES(lower($1),crypt($2,gen_salt('bf')),$3,$4,'OPERATOR',TRUE) "
            "RETURNING id::text,email,full_name,phone,role,email_confirmed",
            {body["email"].get<std::string>(),body["password"].get<std::string>(),
             body["full_name"].get<std::string>(),body.value("phone",std::string{})});
        if(!r.ok()||r.rows()==0) { failure(res,409,"EMAIL_ALREADY_EXISTS","Не удалось создать оператора: проверьте email"); return; }
        success(res,account_json(r),201);
    });

    server.Post("/gcd-lcm", [](const httplib::Request& req, httplib::Response& res) {
        try {
            const auto body = json::parse(req.body);
            if (!body.contains("A") || !body.contains("B") ||
                !body["A"].is_number_integer() || !body["B"].is_number_integer()) {
                failure(res, 400, "VALIDATION_ERROR", "Требуются целые положительные A и B"); return;
            }
            const auto a = body["A"].get<std::int64_t>(), b = body["B"].get<std::int64_t>();
            if (a <= 0 || b <= 0) { failure(res,400,"VALIDATION_ERROR","A и B должны быть положительными"); return; }
            auto x=a,y=b;
            while(y){const auto t=x%y;x=y;y=t;}
            const auto gcd=x;
            if ((a/gcd) > std::numeric_limits<std::int64_t>::max()/b) {
                failure(res,400,"VALIDATION_ERROR","Переполнение НОК"); return;
            }
            success(res, {{"A",a},{"B",b},{"gcd",gcd},{"lcm",(a/gcd)*b}});
        } catch (...) { failure(res,400,"VALIDATION_ERROR","Некорректный JSON"); }
    });

    std::cout << "AutoSalon API: http://localhost:8080/api/v1\n"
              << "Health: http://localhost:8080/health\n"
              << "Swagger specification: docs/openapi-autosalon.yaml\n";
    if (!db.connected())
        std::cerr << "PostgreSQL is not connected: " << db.error() << "\n";
    if (!server.listen("0.0.0.0", 8080)) {
        std::cerr << "Не удалось запустить сервер на порту 8080\n";
        return 1;
    }
    return 0;
}
