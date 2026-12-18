-- Выполнять отдельно от подключённой базы данных (например, из базы postgres).
-- Повторный запуск безопасен, если база уже существует.
SELECT 'CREATE DATABASE autosalon'
WHERE NOT EXISTS (SELECT FROM pg_database WHERE datname = 'autosalon')\gexec
