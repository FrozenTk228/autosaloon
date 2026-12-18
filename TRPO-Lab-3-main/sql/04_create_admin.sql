-- Создание администратора для учебного стенда.
-- Запускайте через psql с переменными, не храните пароль в репозитории:
-- psql -U postgres -d autosalon -v admin_email="admin@autosalon.local" -v admin_password="CHANGE_THIS_PASSWORD" -v admin_full_name="Администратор" -f sql/04_create_admin.sql
INSERT INTO accounts(email, password_hash, full_name, role, email_confirmed, is_blocked)
VALUES (
    lower(:'admin_email'),
    crypt(:'admin_password', gen_salt('bf')),
    :'admin_full_name',
    'ADMIN',
    TRUE,
    FALSE
)
ON CONFLICT (email) DO UPDATE SET
    password_hash = EXCLUDED.password_hash,
    full_name = EXCLUDED.full_name,
    role = 'ADMIN',
    email_confirmed = TRUE,
    is_blocked = FALSE;
