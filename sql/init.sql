-- 在 MySQL 中初始化数据库、表和应用账号
-- 用法：sudo mysql < sql/init.sql    （或 mysql -u root -p < sql/init.sql）

CREATE DATABASE IF NOT EXISTS webapp
    DEFAULT CHARACTER SET utf8mb4
    COLLATE utf8mb4_unicode_ci;

USE webapp;

CREATE TABLE IF NOT EXISTS users (
    id BIGINT UNSIGNED NOT NULL AUTO_INCREMENT,
    username VARCHAR(32) NOT NULL,
    password_hash CHAR(64) NOT NULL,
    created_at TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP,
    PRIMARY KEY (id),
    UNIQUE KEY uk_username (username)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4;

-- 应用账号（本地开发默认口令 webapp_pass，上线请改掉并同步修改 config.ini）
CREATE USER IF NOT EXISTS 'webapp'@'127.0.0.1' IDENTIFIED BY 'webapp_pass';
CREATE USER IF NOT EXISTS 'webapp'@'localhost' IDENTIFIED BY 'webapp_pass';
GRANT SELECT, INSERT, UPDATE, DELETE ON webapp.* TO 'webapp'@'127.0.0.1';
GRANT SELECT, INSERT, UPDATE, DELETE ON webapp.* TO 'webapp'@'localhost';
FLUSH PRIVILEGES;
