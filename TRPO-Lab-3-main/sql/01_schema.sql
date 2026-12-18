-- Схема базы данных автосалона. PostgreSQL 16.
CREATE EXTENSION IF NOT EXISTS pgcrypto;

CREATE TABLE IF NOT EXISTS vehicle_statuses (
    code VARCHAR(24) PRIMARY KEY,
    title VARCHAR(80) NOT NULL UNIQUE,
    sort_order SMALLINT NOT NULL UNIQUE
);

CREATE TABLE IF NOT EXISTS request_statuses (
    code VARCHAR(24) PRIMARY KEY,
    title VARCHAR(80) NOT NULL UNIQUE,
    sort_order SMALLINT NOT NULL UNIQUE
);

CREATE TABLE IF NOT EXISTS trim_levels (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    name VARCHAR(120) NOT NULL UNIQUE,
    description TEXT,
    features JSONB NOT NULL DEFAULT '[]'::jsonb,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    CONSTRAINT trim_features_array CHECK (jsonb_typeof(features) = 'array')
);

CREATE TABLE IF NOT EXISTS accounts (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    email VARCHAR(254) NOT NULL UNIQUE,
    password_hash TEXT NOT NULL,
    full_name VARCHAR(200) NOT NULL,
    phone VARCHAR(32),
    role VARCHAR(16) NOT NULL DEFAULT 'USER'
        CHECK (role IN ('USER', 'OPERATOR', 'ADMIN')),
    email_confirmed BOOLEAN NOT NULL DEFAULT FALSE,
    is_logged_in BOOLEAN NOT NULL DEFAULT FALSE,
    is_blocked BOOLEAN NOT NULL DEFAULT FALSE,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    CONSTRAINT email_lowercase CHECK (email = lower(email))
);

CREATE TABLE IF NOT EXISTS vehicles (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    brand VARCHAR(80) NOT NULL,
    model VARCHAR(100) NOT NULL,
    year SMALLINT NOT NULL CHECK (year BETWEEN 1950 AND 2100),
    price NUMERIC(12,2) NOT NULL CHECK (price > 0),
    body_type VARCHAR(16) NOT NULL
        CHECK (body_type IN ('SEDAN','SUV','HATCHBACK','WAGON','COUPE','OTHER')),
    transmission VARCHAR(16) NOT NULL
        CHECK (transmission IN ('MANUAL','AUTOMATIC','CVT','ROBOT')),
    trim_id UUID NOT NULL REFERENCES trim_levels(id) ON DELETE RESTRICT,
    status_code VARCHAR(24) NOT NULL REFERENCES vehicle_statuses(code),
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE TABLE IF NOT EXISTS requests (
    id UUID PRIMARY KEY DEFAULT gen_random_uuid(),
    vehicle_id UUID REFERENCES vehicles(id) ON DELETE SET NULL,
    client_id UUID NOT NULL REFERENCES accounts(id) ON DELETE RESTRICT,
    operator_id UUID REFERENCES accounts(id) ON DELETE SET NULL,
    request_type VARCHAR(16) NOT NULL CHECK (request_type IN ('PURCHASE','TEST_DRIVE')),
    status_code VARCHAR(24) NOT NULL DEFAULT 'NEW'
        REFERENCES request_statuses(code),
    contact_phone VARCHAR(32) NOT NULL,
    comment TEXT,
    created_at TIMESTAMPTZ NOT NULL DEFAULT now(),
    updated_at TIMESTAMPTZ NOT NULL DEFAULT now()
);

CREATE INDEX IF NOT EXISTS idx_vehicles_catalog ON vehicles(status_code, brand, model);
CREATE INDEX IF NOT EXISTS idx_requests_client_created ON requests(client_id, created_at DESC);
CREATE INDEX IF NOT EXISTS idx_requests_operator_status ON requests(operator_id, status_code);
CREATE INDEX IF NOT EXISTS idx_requests_vehicle_active ON requests(vehicle_id)
    WHERE status_code IN ('NEW','IN_PROGRESS','APPROVED');
CREATE INDEX IF NOT EXISTS idx_accounts_email_lower ON accounts(email);

CREATE OR REPLACE FUNCTION set_updated_at()
RETURNS TRIGGER LANGUAGE plpgsql AS $$
BEGIN
    NEW.updated_at = now();
    RETURN NEW;
END;
$$;

DROP TRIGGER IF EXISTS trg_accounts_updated_at ON accounts;
CREATE TRIGGER trg_accounts_updated_at BEFORE UPDATE ON accounts
FOR EACH ROW EXECUTE FUNCTION set_updated_at();
DROP TRIGGER IF EXISTS trg_vehicles_updated_at ON vehicles;
CREATE TRIGGER trg_vehicles_updated_at BEFORE UPDATE ON vehicles
FOR EACH ROW EXECUTE FUNCTION set_updated_at();
DROP TRIGGER IF EXISTS trg_requests_updated_at ON requests;
CREATE TRIGGER trg_requests_updated_at BEFORE UPDATE ON requests
FOR EACH ROW EXECUTE FUNCTION set_updated_at();
DROP TRIGGER IF EXISTS trg_trim_levels_updated_at ON trim_levels;
CREATE TRIGGER trg_trim_levels_updated_at BEFORE UPDATE ON trim_levels
FOR EACH ROW EXECUTE FUNCTION set_updated_at();
