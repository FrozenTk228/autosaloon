-- Демонстрационные справочники и автомобили. Можно запускать повторно.
INSERT INTO vehicle_statuses(code, title, sort_order) VALUES
 ('AVAILABLE','Доступен',1),
 ('RESERVED','Зарезервирован',2),
 ('SOLD','Продан',3)
ON CONFLICT (code) DO UPDATE SET title=EXCLUDED.title, sort_order=EXCLUDED.sort_order;

INSERT INTO request_statuses(code, title, sort_order) VALUES
 ('NEW','Новая',1),
 ('IN_PROGRESS','В обработке',2),
 ('APPROVED','Подтверждена',3),
 ('REJECTED','Отклонена',4),
 ('COMPLETED','Завершена',5),
 ('CANCELLED','Отменена',6)
ON CONFLICT (code) DO UPDATE SET title=EXCLUDED.title, sort_order=EXCLUDED.sort_order;

INSERT INTO trim_levels(name, description, features) VALUES
 ('Base','Базовая комплектация','["Кондиционер","Мультимедиа"]'::jsonb),
 ('Comfort','Комфортная комплектация','["Климат-контроль","Камера заднего вида","Мультимедиа"]'::jsonb),
 ('Premium','Максимальная комплектация','["Кожаный салон","Климат-контроль","Парктроники","Панорамная крыша"]'::jsonb)
ON CONFLICT (name) DO NOTHING;

INSERT INTO vehicles(brand,model,year,price,body_type,transmission,trim_id,status_code)
SELECT v.brand,v.model,v.year,v.price,v.body_type,v.transmission,t.id,'AVAILABLE'
FROM (VALUES
 ('Geely','Coolray',2024,73500.00,'SUV','AUTOMATIC','Comfort'),
 ('Belgee','X50',2024,68900.00,'SUV','AUTOMATIC','Base'),
 ('Volkswagen','Polo',2022,58900.00,'SEDAN','AUTOMATIC','Premium'),
 ('Toyota','Corolla',2023,82500.00,'SEDAN','CVT','Comfort')
) AS v(brand,model,year,price,body_type,transmission,trim_name)
JOIN trim_levels t ON t.name=v.trim_name
WHERE NOT EXISTS (
 SELECT 1 FROM vehicles x WHERE x.brand=v.brand AND x.model=v.model AND x.year=v.year
);
