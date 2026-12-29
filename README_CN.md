<div align="center">

<img src="./assets/board.svg" alt="五子棋棋盘" width="360" />

# ⚫⚪ PlayHallServer

**轻量级高并发 Linux C++ 五子棋游戏大厅 TCP 服务端**

[English](./README.md) | **简体中文**

[![Language](https://img.shields.io/badge/C%2B%2B-11-00599C?style=flat-square&logo=cplusplus)](https://isocpp.org/)
[![Platform](https://img.shields.io/badge/Platform-Linux%20%7C%20Epoll-FCC624?style=flat-square&logo=linux&logoColor=black)](https://man7.org/linux/man-pages/man7/epoll.7.html)
[![Database](https://img.shields.io/badge/Database-MySQL-4479A1?style=flat-square&logo=mysql&logoColor=white)](https://www.mysql.com/)
[![Protocol](https://img.shields.io/badge/Protocol-Binary%20TCP-2EA043?style=flat-square)](#-运行逻辑与通信协议)
[![License](https://img.shields.io/badge/License-MIT-blue?style=flat-square)](./LICENSE)

</div>

---

## ✨ 核心特性

- **事件驱动网络层**：基于 Linux `epoll`（`EPOLLONESHOT` + `TCP_NODELAY`）实现低延迟实时对局转发与单连接有序收包。
- **动态扩缩容线程池**：自研 POSIX `pthread` 环形队列线程池（10–200 工作线程，50,000 任务队列），由独立 `Manager` 线程按负载自动扩缩容。
- **清晰四层解耦架构**：网络层（`Block_Epoll_Net`）→ 核心分发层（`TcpKernel`）→ 业务逻辑层（`CLogic`）→ 数据与状态层（`CMysql`）。
- **生产级稳定性加固**：定长长度前缀防拆包与 64KB 包长上限校验、屏蔽 `SIGPIPE`、SQL 参数转义防注入、MySQL 断线自动重连、`std::shared_ptr` 防悬垂指针以及客户端异常掉线自动清理房间。

> 📋 完整代码审查记录、修复原因及变更日志见：[doc/OPTIMIZATION.md](./doc/OPTIMIZATION.md)

---

## 🛠️ 技术栈

| 维度 | 选型与说明 |
| --- | --- |
| **开发语言** | C++11（`-std=gnu++11`） |
| **运行平台与网络** | Linux TCP Socket + `epoll`（监听 fd 非阻塞 LT；客户端 fd 阻塞 + `EPOLLONESHOT`）+ `TCP_NODELAY` |
| **并发模型** | 自研 POSIX `pthread` 动态线程池（互斥锁 + 条件变量 + 环形任务队列 + `Manager` 管理线程） |
| **数据存储** | MySQL + `libmysqlclient`（`CMysql` 封装：互斥锁串行保护、`utf8mb4`、`mysql_ping` 自动重连、SQL 转义） |
| **内存状态** | 线程安全 `MyMap<K, V>`（`sockfd -> myevent_s*`、`userid -> shared_ptr<UserInfo>`、`sockfd -> userid`）+ 120 房间 `vector<list<int>>` |
| **通信协议** | 自定义长度前缀二进制 TCP 协议（4 字节包长 + 4 字节 `PackType` + 结构体载荷） |
| **构建方式** | GNU Make（`src/makefile`）/ qmake（`PlayHallServer.pro`，纯控制台 C++ 工程，无 Qt 依赖） |

---

## 📂 项目目录结构

```text
PROJECT_Five_in_a_Row_SERVER/
├── README.md                  # 英文说明文档（主版本）
├── README_CN.md               # 简体中文说明文档
├── PlayHallServer.pro         # qmake / Qt Creator 工程配置文件
├── .gitattributes             # 统一仓库文本文件换行符为 LF
├── LICENSE                    # MIT 开源许可证
├── assets/
│   └── board.svg              # README 五子棋棋盘矢量头图
├── doc/
│   ├── OPTIMIZATION.md        # 代码审查问题清单、修复原因与优化迭代记录
│   └── DEPLOYMENT.md          # 云服务器部署过程、排错记录与日常运维指南
├── sql/
│   └── init.sql               # MySQL 数据库与 t_user 初始化建表脚本
├── include/
│   ├── packdef.h              # 全局常量、数据库默认配置、二进制协议与结构体定义
│   ├── block_epoll_net.h      # Epoll 网络层、事件封装 myevent_s 与线程安全 MyMap
│   ├── Thread_pool.h          # 动态线程池结构与接口定义
│   ├── TCPKernel.h            # 单例核心调度类 TcpKernel 与协议映射宏
│   ├── clogic.h               # 业务逻辑处理类 CLogic
│   ├── Mysql.h                # MySQL 数据库连接、转义与读写封装 CMysql
│   └── err_str.h              # 错误打印退出辅助声明
└── src/
    ├── main.cpp               # 程序入口（屏蔽 SIGPIPE、解析监听端口）
    ├── block_epoll_net.cpp    # Epoll 事件循环、收发包与断线清理回调
    ├── Thread_pool.cpp        # 线程池生产/消费及动态扩缩容管理线程实现
    ├── TCPKernel.cpp          # 初始化网络/数据库/逻辑层、读取环境变量及分发数据
    ├── clogic.cpp             # 注册、登录、专区、房间管理及五子棋对局转发业务
    ├── Mysql.cpp              # libmysqlclient 查询、重连与转义实现
    ├── err_str.cpp            # 错误处理辅助实现
    └── makefile               # Linux 编译脚本（含头文件增量依赖）
```

---

## 🏗️ 系统架构

服务端将数据读取与业务处理拆分为线程池中的两阶段异步任务，避免数据库查询或房间广播阻塞网络收包：

```mermaid
flowchart TD
    Client["五子棋客户端 (TCP)"] <-->|"4B包长 + 二进制协议包"| Epoll["Block_Epoll_Net (epoll_wait 事件循环)"]

    subgraph NetworkLayer["网络与并发层"]
        Epoll -->|"新连接 EPOLLIN"| Accept["accept_event (注册 EPOLLIN | EPOLLONESHOT)"]
        Epoll -->|"可读 / 异常断连"| RecvEvent["recv_event (投递 recv_task)"]
        RecvEvent --> Pool["thread_pool (工作线程 Custom + 管理线程 Manager)"]
        Pool -->|"1. 读取完整数据包"| RecvTask["recv_task (重挂 EPOLLONESHOT / 断线回调)"]
        RecvTask -->|"2. 投递 DataBuffer"| BufferDeal["Buffer_Deal"]
    end

    subgraph KernelLayer["核心调度层"]
        BufferDeal -->|"回调 DealData / DealClose"| Kernel["TcpKernel (单例)"]
        Kernel -->|"查 m_NetPackMap[type - 10000]"| Dispatch["成员函数指针分发"]
    end

    subgraph LogicLayer["业务逻辑层 (CLogic)"]
        Dispatch --> Auth["账号业务: RegisterRq / LoginRq"]
        Dispatch --> Lobby["大厅与房间: 专区 / 房间管理 / 断线自动退房"]
        Dispatch --> Game["五子棋转发: FIL_MsgSendRq / FIL_PieceDownRq"]
    end

    subgraph StorageLayer["数据与状态层"]
        Auth --> Mysql["CMysql (MySQL PlayHall.t_user)"]
        Auth --> UserMap["m_mapIdToUserInfo & m_mapSockfdToId"]
        Lobby --> UserMap
        Lobby --> RoomList["m_roomUserList[1..120] (互斥锁保护)"]
        Game --> RoomList
        Game --> UserMap
    end

    LogicLayer -->|"SendData (MSG_NOSIGNAL)"| Epoll
```

### 核心模块职责

- **`TcpKernel`（内核层）**：单例调度器，负责读取数据库环境变量并拉起 `CMysql`、`Block_Epoll_Net` 和 `CLogic`，通过 `m_NetPackMap` 将协议号映射到具体业务处理函数。
- **`Block_Epoll_Net`（网络层）**：管理 `listenfd` 与客户端连接的 epoll 事件。采用 `EPOLLONESHOT` 防止同连接并发读，内置 64KB 包长合法性校验与整包读写，客户端断连时通过 `close_callback` 通知业务层清理。
- **`thread_pool`（线程池）**：环形队列生产者-消费者模型，工作线程采用分离态（`PTHREAD_CREATE_DETACHED`）防止栈内存泄漏，`Manager` 线程周期性根据队列积压和忙碌比例自动扩缩容。
- **`CLogic`（业务层）**：处理注册/登录、游戏专区、1~120 号房间（每房 2 人：`_host` 与 `_player`）、对局指令转发以及异常掉线自动清理房间占位。
- **`CMysql`（数据层）**：封装 `libmysqlclient`，提供线程安全查询、结果集释放、`NULL` 判空、`mysql_ping` 自动重连以及 `mysql_real_escape_string` 转义防注入。

---

## ⚙️ 运行逻辑与通信协议

### 启动流程

1. `main()` 屏蔽 `SIGPIPE` 信号，解析命令行监听端口 `argv[1]`（默认 `8000`），调用 `TcpKernel::GetInstance()->Open(port)`。
2. `TcpKernel::Open()` 初始化随机数种子、连接 MySQL（优先读取环境变量，回退至 `packdef.h` 默认值）、启动线程池与 epoll 监听并完成协议路由注册。
3. `TcpKernel::EventLoop()` 进入 `epoll_wait` 主循环，持续响应新连接、业务帧与断连清理。

### 数据封包与拆包格式

```text
+------------------+--------------------+-----------------------------+
|  4 bytes (int)   |  4 bytes (int)     |     N - 4 bytes             |
|  packsize (nlen) |  PackType (协议号)  |     协议结构体其余字段       |
+------------------+--------------------+-----------------------------+
|<-- 帧长度前缀 --->|<------------- 数据包 struct (nlen) -------------->|
```

### 协议一览表（`_DEF_PACK_BASE = 10000`）

| 协议号 | 宏定义 | 协议结构体 | 方向 | 说明 |
| --- | --- | --- | --- | --- |
| 10000 | `_DEF_PACK_REGISTER_RQ` | `STRU_REGISTER_RQ` | C -> S | 用户注册请求（手机号、昵称、密码） |
| 10001 | `_DEF_PACK_REGISTER_RS` | `STRU_REGISTER_RS` | S -> C | 注册结果（成功 / 手机号已存在 / 昵称已存在 / 入库失败） |
| 10002 | `_DEF_PACK_LOGIN_RQ` | `STRU_LOGIN_RQ` | C -> S | 用户登录请求（手机号、密码） |
| 10003 | `_DEF_PACK_LOGIN_RS` | `STRU_LOGIN_RS` | S -> C | 登录结果（成功返回 `userid`、`name`） |
| 10004 | `DEF_PACK_JOIN_ZONE` | `STRU_JOIN_ZONE` | C -> S | 加入游戏专区（五子棋 `Five_in_Line = 0x10`） |
| 10005 | `DEF_PACK_LEAVE_ZONE` | `STRU_LEAVE_ZONE` | C -> S | 离开当前专区 |
| 10006 | `DEF_JOIN_ROOM_RQ` | `STRU_JOIN_ROOM_RQ` | C -> S | 请求加入指定房间（`1~120`） |
| 10007 | `DEF_JOIN_ROOM_RS` | `STRU_JOIN_ROOM_RS` | S -> C | 加入房间回复（成功/失败及身份 `_host` / `_player`） |
| 10008 | `DEF_ROOM_MEMBER` | `STRU_ROOM_MEMBER` | S -> C | 房间内成员信息双向同步 |
| 10009 | `DEF_LEAVE_ROOM_RQ` | `STRU_LEAVE_ROOM_RQ` | C <-> S | 退出房间（转发给房内成员；房主退出解散房间） |
| 10010 | `DEF_ZONE_ROOM_INFO` | `STRU_ZONE_ROOM_INFO` | S -> C | 返回专区内 1~120 号房间人数数组 |
| 10011 | `DEF_ZONE_INFO_RQ` | `STRU_ZONE_INFO_RQ` | C -> S | 查询专区内各房间人数 |
| 10012 | `DEF_FIL_ROOM_READY` | `STRU_FIL_RQ` | C <-> S | 五子棋：玩家准备（房内广播转发） |
| 10013 | `DEF_FIL_GAME_START` | `STRU_FIL_RQ` | C <-> S | 五子棋：开始对局（房内广播转发） |
| 10014 | `DEF_FIL_AI_BEGIN` | `STRU_FIL_RQ` | C <-> S | 五子棋：开启托管（房内广播转发） |
| 10015 | `DEF_FIL_AI_END` | `STRU_FIL_RQ` | C <-> S | 五子棋：取消托管（房内广播转发） |
| 10016 | `DEF_FIL_DISCARD_THIS` | `STRU_FIL_RQ` | C <-> S | 五子棋：本回合弃权（房内广播转发） |
| 10017 | `DEF_FIL_SURREND` | `STRU_FIL_RQ` | C <-> S | 五子棋：认输投降（房内广播转发） |
| 10018 | `DEF_FIL_PIECEDOWN` | `STRU_FIL_PIECEDOWN` | C <-> S | 五子棋：落子坐标 `(x, y)` 与棋色 `color` 广播转发 |
| 10019 | `DEF_FIL_WIN` | `STRU_FIL_RQ` | C <-> S | 五子棋：对局胜利通知（房内广播转发） |

### 典型对局交互时序

```mermaid
sequenceDiagram
    participant P1 as 玩家A (房主)
    participant S as PlayHallServer
    participant P2 as 玩家B (挑战者)

    P1->>S: _DEF_PACK_LOGIN_RQ (登录)
    S-->>P1: _DEF_PACK_LOGIN_RS (userid, name)
    P1->>S: DEF_PACK_JOIN_ZONE (Five_in_Line)
    P1->>S: DEF_ZONE_INFO_RQ (查询房间人数)
    S-->>P1: DEF_ZONE_ROOM_INFO (roomInfo[1..120])

    P1->>S: DEF_JOIN_ROOM_RQ (roomid=1)
    S-->>P1: DEF_JOIN_ROOM_RS (_host, result=1)
    S-->>P1: DEF_ROOM_MEMBER (玩家A信息)

    P2->>S: DEF_JOIN_ROOM_RQ (roomid=1)
    S-->>P2: DEF_JOIN_ROOM_RS (_player, result=1)
    S-->>P2: DEF_ROOM_MEMBER (玩家A & 玩家B信息)
    S-->>P1: DEF_ROOM_MEMBER (玩家B信息)

    P1->>S: DEF_FIL_ROOM_READY / DEF_FIL_GAME_START
    S-->>P1: 广播给房间内成员
    S-->>P2: 广播给房间内成员

    P1->>S: DEF_FIL_PIECEDOWN (x, y, color)
    S-->>P1: 广播落子
    S-->>P2: 广播落子

    P1->>S: DEF_LEAVE_ROOM_RQ (或异常掉线)
    S-->>P2: 转发离开通知并清理房间
```

---

## 🚀 快速开始（Linux）

### 1. 安装依赖

- **Ubuntu / Debian**
  ```bash
  sudo apt update
  sudo apt install -y g++ make libmysqlclient-dev mysql-server
  ```
- **CentOS / Rocky / AlmaLinux**
  ```bash
  sudo dnf install -y gcc-c++ make mysql-devel mysql-server
  ```

### 2. 初始化数据库

直接导入仓库自带的建表脚本 [sql/init.sql](./sql/init.sql) 即可创建 `PlayHall` 数据库与 `t_user` 表：

```bash
mysql -u root -p < sql/init.sql
```

### 3. 编译与启动

推荐在生产环境通过环境变量注入数据库配置（未设置时回退到 `include/packdef.h` 中的默认值）：

| 环境变量 | 说明 | 默认回退值 |
| --- | --- | --- |
| `DB_HOST` | MySQL 地址 | `localhost` |
| `DB_USER` | MySQL 用户名 | `root` |
| `DB_PWD` | MySQL 密码 | `12345` |
| `DB_NAME` | 数据库名 | `PlayHall` |

```bash
cd src
make
DB_HOST=127.0.0.1 DB_USER=root DB_PWD=your_password DB_NAME=PlayHall ./server 8000
```

- 端口参数可选，默认监听 `8000`。
- 若部署至公网服务器，请确保云安全组 / 防火墙已放行对应 TCP 端口。

---

## 📚 文档与许可证

- [README.md](./README.md) — English Documentation
- [doc/OPTIMIZATION.md](./doc/OPTIMIZATION.md) — 代码审查问题清单、修复原因与优化变更日志
- [doc/DEPLOYMENT.md](./doc/DEPLOYMENT.md) — 云服务器部署过程、问题排查与日常运维记录
- 本项目基于 [MIT License](./LICENSE) 开源 — Copyright © 2026 JsSun
