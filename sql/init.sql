-- PlayHall 五子棋大厅服务端数据库初始化脚本
CREATE DATABASE IF NOT EXISTS `PlayHall`
    DEFAULT CHARACTER SET utf8mb4
    COLLATE utf8mb4_unicode_ci;

USE `PlayHall`;

CREATE TABLE IF NOT EXISTS `t_user` (
    `id` INT NOT NULL AUTO_INCREMENT COMMENT '用户唯一ID',
    `tel` VARCHAR(40) NOT NULL COMMENT '手机号',
    `password` VARCHAR(40) NOT NULL COMMENT '登录密码',
    `name` VARCHAR(40) NOT NULL COMMENT '用户昵称',
    PRIMARY KEY (`id`),
    UNIQUE KEY `uk_tel` (`tel`),
    UNIQUE KEY `uk_name` (`name`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='用户信息表';
