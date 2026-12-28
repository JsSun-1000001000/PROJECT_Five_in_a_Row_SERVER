# PROJECT_Five_in_a_Row_SERVER (PlayHallServer)

基于 Linux C++ 实现的五子棋游戏大厅 TCP 服务端（`PlayHallServer`），提供用户注册登录、游戏专区与房间状态同步、房间成员管理以及五子棋对局指令与落子转发能力。

> 服务端代码审查与优化跟踪清单见：[doc/OPTIMIZATION.md](./doc/OPTIMIZATION.md)

---

## 1. 技术栈

| 维度 | 选型与说明 |
| --- | --- |
| 开发语言 | C++11 (`-std=gnu++11`) |
| 运行平台 | Linux（依赖 `sys/epoll.h`、`pthread.h`、`arpa/inet.h`） |
| 网络模型 | TCP Socket + `epoll`（监听 fd 非阻塞 LT 模式；客户端 fd 阻塞 + `EPOLLONESHOT`）+ `TCP_NODELAY`（禁用 Nagle 降低对局延迟） |
| 并发模型 | 自研动态扩缩容 POSIX 线程池（`pthread` 互斥锁 + 条件变量 + 环形任务队列；初始 10 线程，上限 200 线程，队列上限 50000，含 `Manager` 线程） |
| 数据存储 | MySQL + `libmysqlclient`（封装 `CMysql`，通过互斥锁保证并发查询串行化） |
| 内存状态 | 线程安全 `MyMap<K, V>`（维护 `sockfd -> myevent_s*`、`userid -> UserInfo*`）+ `vector<list<int>>`（120 个房间成员列表） |
| 通信协议 | 自定义定长二进制 TCP 协议（4 字节包体长度前缀 + `PackType` 协议头 + 协议结构体） |
| 构建方式 | GNU Make（`src/makefile`）/ Qt Creator 工程（`PlayHallServer.pro`，纯控制台 C++ 项目，不依赖 Qt 库） |

---

## 2. 项目目录结构

```text
PROJECT_Five_in_a_Row_SERVER/
├── README.md                  # 项目说明文档（架构、运行逻辑、协议与构建）
├── PlayHallServer.pro         # qmake / Qt Creator 工程配置文件
├── .gitattributes             # 统一仓库文本文件换行符为 LF
├── LICENSE                    # 开源许可证
├── doc/
│   └── OPTIMIZATION.md        # 代码审查问题清单、修复原因与优化迭代记录
├── sql/
│   └── init.sql               # MySQL 数据库与 t_user 初始化建表脚本
├── include/
│   ├── packdef.h              # 全局常量、数据库默认配置、二进制协议与结构体定义
│   ├── block_epoll_net.h      # Epoll 网络层、事件封装 myevent_s 与线程安全 MyMap
│   ├── Thread_pool.h          # 动态线程池结构与接口定义
│   ├── TCPKernel.h            # 单例核心调度类 TcpKernel 与协议映射宏
│   ├── clogic.h               # 业务逻辑处理类 CLogic
│   ├── Mysql.h                # MySQL 数据库连接与读写封装 CMysql
│   └── err_str.h              # 错误打印退出辅助声明
└── src/
    ├── main.cpp               # 程序入口，解析端口并启动 TcpKernel
    ├── block_epoll_net.cpp    # Epoll 事件循环、收发包与线程池任务投递
    ├── Thread_pool.cpp        # 线程池生产/消费及动态扩缩容管理线程实现
    ├── TCPKernel.cpp          # 初始化网络/数据库/逻辑层及按协议号分发数据
    ├── clogic.cpp             # 注册、登录、专区、房间及五子棋对局转发业务
    ├── Mysql.cpp              # libmysqlclient 连接、查询与更新实现
    ├── err_str.cpp            # 错误处理辅助实现
    └── makefile               # Linux 编译脚本
```

---

## 3. 系统架构

项目采用典型的**四层解耦架构**（网络层 -> 核心分发层 -> 业务逻辑层 -> 数据与状态层），网络数据接收与业务处理通过线程池实现异步解耦：

```mermaid
flowchart TD
    Client["五子棋客户端 (TCP)"] <-->|"4B包长 + 二进制协议包"| Epoll["Block_Epoll_Net (epoll_wait 事件循环)"]

    subgraph NetworkLayer["网络与并发层"]
        Epoll -->|"新连接 EPOLLIN"| Accept["accept_event (注册 EPOLLIN | EPOLLONESHOT)"]
        Epoll -->|"可读事件 EPOLLIN"| RecvEvent["recv_event (投递 recv_task)"]
        RecvEvent --> Pool["thread_pool (工作线程 Custom + 管理线程 Manager)"]
        Pool -->|"1. 读取完整数据包"| RecvTask["recv_task (重挂 EPOLLONESHOT)"]
        RecvTask -->|"2. 投递 DataBuffer"| BufferDeal["Buffer_Deal"]
    end

    subgraph KernelLayer["核心调度层"]
        BufferDeal -->|"回调 DealData"| Kernel["TcpKernel (单例)"]
        Kernel -->|"查 m_NetPackMap[type - 10000]"| Dispatch["成员函数指针分发"]
    end

    subgraph LogicLayer["业务逻辑层 (CLogic)"]
        Dispatch --> Auth["账号业务: RegisterRq / LoginRq"]
        Dispatch --> Lobby["大厅与房间: JoinZone / LeaveZone / ZoneInfo / JoinRoom / LeaveRoom"]
        Dispatch --> Game["五子棋转发: FIL_MsgSendRq / FIL_PieceDownRq"]
    end

    subgraph StorageLayer["数据与状态层"]
        Auth --> Mysql["CMysql (MySQL PlayHall.t_user)"]
        Auth --> UserMap["m_mapIdToUserInfo (userid -> UserInfo*)"]
        Lobby --> UserMap
        Lobby --> RoomList["m_roomUserList[1..120] (房间成员列表)"]
        Game --> RoomList
        Game --> UserMap
    end

    LogicLayer -->|"SendData"| Epoll
```

### 核心模块职责

- **`TcpKernel`（内核层）**：单例对象，负责统一拉起数据库、网络层和业务层；通过函数指针表 `m_NetPackMap` 将协议号（`_DEF_PACK_BASE + N`）映射到 `CLogic` 的具体成员函数。
- **`Block_Epoll_Net`（网络层）**：管理 `listenfd` 与客户端 `clientfd` 的 epoll 事件。客户端套接字注册 `EPOLLONESHOT`，保证同一套接字同一时刻只被一个工作线程读取；读完完整包后将 `DataBuffer` 二次投递给线程池执行业务回调，随后重新注册监听事件。
- **`thread_pool`（线程池）**：基于环形队列的生产者-消费者模型。`Custom` 工作线程消费 `recv_task` 和 `Buffer_Deal`；`Manager` 线程周期性（每 10 秒）巡检负载并执行线程扩容/缩容。
- **`CLogic`（业务层）**：处理账号、专区、房间与对局转发。当前房间列表采用 `vector<list<int>>(121)`（保留索引 `0`，实际房间号为 `1~120`），每房最多容纳 2 名对局玩家（首位为房主 `_host`，次位为玩家 `_player`）。
- **`CMysql`（数据层）**：封装 `libmysqlclient` C API，提供连接、查询（按行平铺存入 `list<string>`）与更新能力，内部加 `pthread_mutex_t` 保护单一数据库连接句柄。

---

## 4. 运行逻辑

### 4.1 启动与事件循环流程

1. **`main()`**：读取命令行参数 `argv[1]` 作为监听端口（默认 `8000`），获取 `TcpKernel` 单例。
2. **`TcpKernel::Open(port)`**：
   - 初始化随机数种子（`initRand`）；
   - 创建 `CMysql` 并连接 MySQL 数据库（默认 `localhost` / `PlayHall`）；
   - 创建 `Block_Epoll_Net` 并调用 `InitNet(port, &TcpKernel::DealData)`：启动线程池 -> 创建并绑定监听 Socket（开启 `SO_REUSEADDR` 与非阻塞）-> 创建 `epoll` 实例并将 `listenfd` 上树；
   - 创建 `CLogic` 并调用 `setNetPackMap()` 完成协议路由注册。
3. **`TcpKernel::EventLoop()`**：进入 `Block_Epoll_Net::EventLoop()` 的 `epoll_wait` 主循环，持续响应新连接与数据可读事件。

### 4.2 数据封包与拆包格式

服务端与客户端之间通过**长度前缀（Length-Prefixed）二进制帧**解决 TCP 粘包/拆包问题：

```text
+------------------+--------------------+-----------------------------+
|  4 bytes (int)   |  4 bytes (int)     |     N - 4 bytes             |
|  packsize (nlen) |  PackType (协议号)  |     协议结构体其余字段       |
+------------------+--------------------+-----------------------------+
|<-- 帧长度前缀 --->|<------------- 数据包 struct (nlen) -------------->|
```

- **接收路径**：`recv_task` 先读取 4 字节 `nPackSize`，再按 `nPackSize` 循环接收完整数据包，封装成 `DataBuffer` 交给 `Buffer_Deal`，最终回调 `TcpKernel::DealData`。
- **发送路径**：`Block_Epoll_Net::SendData` 将 4 字节长度 `nlen` 与包体合并写入连续缓冲区后一次性 `send`，避免多线程并发写导致包头与包体穿插。

### 4.3 协议一览表（`include/packdef.h`）

基础协议号 `_DEF_PACK_BASE = 10000`：

| 协议号 | 宏定义 | 协议结构体 | 方向 | 说明 |
| --- | --- | --- | --- | --- |
| 10000 | `_DEF_PACK_REGISTER_RQ` | `STRU_REGISTER_RQ` | C -> S | 用户注册请求（手机号、昵称、密码） |
| 10001 | `_DEF_PACK_REGISTER_RS` | `STRU_REGISTER_RS` | S -> C | 注册结果（成功 / 手机号已存在 / 昵称已存在 / 入库失败） |
| 10002 | `_DEF_PACK_LOGIN_RQ` | `STRU_LOGIN_RQ` | C -> S | 用户登录请求（手机号、密码） |
| 10003 | `_DEF_PACK_LOGIN_RS` | `STRU_LOGIN_RS` | S -> C | 登录结果（成功返回 `userid`、`name`） |
| 10004 | `DEF_PACK_JOIN_ZONE` | `STRU_JOIN_ZONE` | C -> S | 加入游戏专区（五子棋 `Five_in_Line = 0x10`） |
| 10005 | `DEF_PACK_LEAVE_ZONE` | `STRU_LEAVE_ZONE` | C -> S | 离开当前专区 |
| 10006 | `DEF_JOIN_ROOM_RQ` | `STRU_JOIN_ROOM_RQ` | C -> S | 请求加入指定房间（`roomid`：`1~120`） |
| 10007 | `DEF_JOIN_ROOM_RS` | `STRU_JOIN_ROOM_RS` | S -> C | 加入房间回复（成功/失败及身份 `_host`/`_player`） |
| 10008 | `DEF_ROOM_MEMBER` | `STRU_ROOM_MEMBER` | S -> C | 房间内成员信息同步（双向通知房内玩家） |
| 10009 | `DEF_LEAVE_ROOM_RQ` | `STRU_LEAVE_ROOM_RQ` | C <-> S | 退出房间（转发给房内其他人；房主退出则清空房间） |
| 10010 | `DEF_ZONE_ROOM_INFO` | `STRU_ZONE_ROOM_INFO` | S -> C | 返回专区内 1~120 号房间当前人数数组 |
| 10011 | `DEF_ZONE_INFO_RQ` | `STRU_ZONE_INFO_RQ` | C -> S | 客户端查询专区内各房间人数 |
| 10012 | `DEF_FIL_ROOM_READY` | `STRU_FIL_RQ` | C <-> S | 五子棋：玩家准备（房内广播转发） |
| 10013 | `DEF_FIL_GAME_START` | `STRU_FIL_RQ` | C <-> S | 五子棋：开始对局（房内广播转发） |
| 10014 | `DEF_FIL_AI_BEGIN` | `STRU_FIL_RQ` | C <-> S | 五子棋：开启托管（房内广播转发） |
| 10015 | `DEF_FIL_AI_END` | `STRU_FIL_RQ` | C <-> S | 五子棋：取消托管（房内广播转发） |
| 10016 | `DEF_FIL_DISCARD_THIS` | `STRU_FIL_RQ` | C <-> S | 五子棋：本回合弃权（房内广播转发） |
| 10017 | `DEF_FIL_SURREND` | `STRU_FIL_RQ` | C <-> S | 五子棋：认输投降（房内广播转发） |
| 10018 | `DEF_FIL_PIECEDOWN` | `STRU_FIL_PIECEDOWN` | C <-> S | 五子棋：落子坐标 `(x, y)` 与棋色 `color` 广播转发 |
| 10019 | `DEF_FIL_WIN` | `STRU_FIL_RQ` | C <-> S | 五子棋：对局胜利通知（房内广播转发） |

### 4.4 典型对局交互时序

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
    S-->>P1: DEF_JOIN_ROOM_RS (status=_host, result=1)
    S-->>P1: DEF_ROOM_MEMBER (玩家A信息)

    P2->>S: DEF_JOIN_ROOM_RQ (roomid=1)
    S-->>P2: DEF_JOIN_ROOM_RS (status=_player, result=1)
    S-->>P2: DEF_ROOM_MEMBER (玩家A信息 & 玩家B信息)
    S-->>P1: DEF_ROOM_MEMBER (玩家B信息)

    P1->>S: DEF_FIL_ROOM_READY / DEF_FIL_GAME_START
    S-->>P1: 广播给房间内成员
    S-->>P2: 广播给房间内成员

    P1->>S: DEF_FIL_PIECEDOWN (x, y, color)
    S-->>P1: 广播落子
    S-->>P2: 广播落子

    P1->>S: DEF_LEAVE_ROOM_RQ (status=_host)
    S-->>P2: 转发房主退出（解散房间）
```

---

## 5. 环境依赖与构建运行

### 5.1 依赖安装（Linux）

- **Ubuntu / Debian**
  ```bash
  sudo apt update
  sudo apt install -y g++ make libmysqlclient-dev mysql-server
  ```
- **CentOS / Rocky / AlmaLinux**
  ```bash
  sudo dnf install -y gcc-c++ make mysql-devel mysql-server
  ```

### 5.2 初始化数据库

仓库已提供建表脚本 [sql/init.sql](./sql/init.sql)，在 MySQL 中直接导入即可创建 `PlayHall` 数据库及 `t_user` 表（含手机号与昵称唯一索引）：

```bash
mysql -u root -p < sql/init.sql
```

### 5.3 编译与启动

服务端支持通过环境变量覆盖 `include/packdef.h` 中的默认数据库配置（推荐在生产环境使用，避免将密码硬编码进源码）：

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

- 端口参数可选，不传时默认监听 `8000`。
- 若需部署至公网服务器，请确保云防火墙 / 安全组已放行对应 TCP 端口。

---

## 6. 文档索引

- [doc/OPTIMIZATION.md](./doc/OPTIMIZATION.md)：代码审查发现的问题清单（按文件分类）、修复优先级路线图与优化迭代记录。
