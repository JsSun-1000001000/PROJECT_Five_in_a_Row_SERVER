<div align="center">

<img src="./assets/board.svg" alt="Five-in-a-Row Gomoku Board" width="360" />

# ⚫⚪ PlayHallServer

**A lightweight, high-concurrency Linux C++ TCP game lobby & Five-in-a-Row (Gomoku) server**

**English** | [简体中文](./README_CN.md)

[![Language](https://img.shields.io/badge/C%2B%2B-11-00599C?style=flat-square&logo=cplusplus)](https://isocpp.org/)
[![Platform](https://img.shields.io/badge/Platform-Linux%20%7C%20Epoll-FCC624?style=flat-square&logo=linux&logoColor=black)](https://man7.org/linux/man-pages/man7/epoll.7.html)
[![Database](https://img.shields.io/badge/Database-MySQL-4479A1?style=flat-square&logo=mysql&logoColor=white)](https://www.mysql.com/)
[![Protocol](https://img.shields.io/badge/Protocol-Binary%20TCP-2EA043?style=flat-square)](#-wire-protocol--packets)
[![License](https://img.shields.io/badge/License-MIT-blue?style=flat-square)](./LICENSE)

</div>

---

## ✨ Highlights

- **Event-Driven Networking**: Built on Linux `epoll` (`EPOLLONESHOT` + `TCP_NODELAY`) to guarantee ordered per-socket reads and low-latency real-time move relays.
- **Dynamic Thread Pool**: Custom POSIX `pthread` ring-buffer thread pool (10–200 workers, 50,000 task queue) with automatic scale-up / scale-down via a dedicated manager thread.
- **Decoupled 4-Layer Architecture**: Clean separation across Network (`Block_Epoll_Net`), Core Dispatcher (`TcpKernel`), Business Logic (`CLogic`), and Storage (`CMysql`).
- **Battle-Ready Hardening**: Length-prefixed framing with strict packet size limits, `SIGPIPE` protection, SQL escaping, auto-reconnecting MySQL client, `std::shared_ptr` session safety, and automatic room cleanup on unexpected disconnects.

> 📋 For the full code audit, bug-fix rationale, and changelog, see [doc/OPTIMIZATION.md](./doc/OPTIMIZATION.md).

---

## 🛠️ Tech Stack

| Layer | Technology & Details |
| --- | --- |
| **Language** | C++11 (`-std=gnu++11`) |
| **OS & Networking** | Linux TCP Socket, `epoll` (non-blocking LT listener + blocking `EPOLLONESHOT` client fds), `TCP_NODELAY` |
| **Concurrency** | Custom POSIX `pthread` thread pool (mutex + condition variables + circular task queue + `Manager` thread) |
| **Persistence** | MySQL via `libmysqlclient` (`CMysql` wrapper with mutex serialization, `utf8mb4`, `mysql_ping` auto-reconnect, SQL escaping) |
| **In-Memory State** | Thread-safe `MyMap<K, V>` (`sockfd -> myevent_s*`, `userid -> shared_ptr<UserInfo>`, `sockfd -> userid`) + 120-room `vector<list<int>>` |
| **Protocol** | Custom length-prefixed binary TCP framing (`4B length + 4B PackType + payload`) |
| **Build System** | GNU Make (`src/makefile`) / qmake (`PlayHallServer.pro`, pure C++ console target with no Qt dependency) |

---

## 📂 Project Structure

```text
PROJECT_Five_in_a_Row_SERVER/
├── README.md                  # English documentation (default)
├── README_CN.md               # Simplified Chinese documentation
├── PlayHallServer.pro         # qmake / Qt Creator project file
├── .gitattributes             # Enforces LF line endings for Linux builds
├── LICENSE                    # MIT License
├── assets/
│   └── board.svg              # Gomoku board SVG banner for README
├── doc/
│   ├── OPTIMIZATION.md        # Code audit checklist, fix rationale & changelog
│   └── DEPLOYMENT.md          # Cloud server deployment, troubleshooting & ops guide
├── sql/
│   └── init.sql               # MySQL schema initialization (PlayHall.t_user)
├── include/
│   ├── packdef.h              # Constants, default DB config, binary protocol definitions
│   ├── block_epoll_net.h      # Epoll network engine, myevent_s & thread-safe MyMap
│   ├── Thread_pool.h          # Dynamic POSIX thread pool interface
│   ├── TCPKernel.h            # Singleton core kernel & protocol dispatch table
│   ├── clogic.h               # Game lobby, room & Gomoku business logic
│   ├── Mysql.h                # Thread-safe MySQL wrapper interface
│   └── err_str.h              # Error helper declaration
└── src/
    ├── main.cpp               # Entry point (SIGPIPE guard, CLI port parsing)
    ├── block_epoll_net.cpp    # Epoll loop, framing recv/send & disconnect hook
    ├── Thread_pool.cpp        # Producer/consumer & auto-scaling manager threads
    ├── TCPKernel.cpp          # Lifecycle bootstrap, env config & packet routing
    ├── clogic.cpp             # Auth, zone/room management & match relay handlers
    ├── Mysql.cpp              # libmysqlclient query, reconnect & escaping impl
    ├── err_str.cpp            # Error helper implementation
    └── makefile               # Linux build script with header dependency tracking
```

---

## 🏗️ System Architecture

Network I/O reading and business packet handling are split into two asynchronous stages on the thread pool so slow database or broadcast work never stalls socket reads:

```mermaid
flowchart TD
    Client["Gomoku Client (TCP)"] <-->|"4B Length + Binary Packet"| Epoll["Block_Epoll_Net (epoll_wait Loop)"]

    subgraph NetworkLayer["Network & Concurrency Layer"]
        Epoll -->|"New Connection"| Accept["accept_event (EPOLLIN | EPOLLONESHOT)"]
        Epoll -->|"Readable / Err / Hup"| RecvEvent["recv_event (enqueue recv_task)"]
        RecvEvent --> Pool["thread_pool (Custom Workers + Manager)"]
        Pool -->|"1. Read Full Frame"| RecvTask["recv_task (re-arm EPOLLONESHOT / close hook)"]
        RecvTask -->|"2. Enqueue DataBuffer"| BufferDeal["Buffer_Deal"]
    end

    subgraph KernelLayer["Core Dispatch Layer"]
        BufferDeal -->|"DealData / DealClose"| Kernel["TcpKernel (Singleton)"]
        Kernel -->|"Lookup m_NetPackMap[type - 10000]"| Dispatch["Handler Dispatch"]
    end

    subgraph LogicLayer["Business Logic Layer (CLogic)"]
        Dispatch --> Auth["Account: RegisterRq / LoginRq"]
        Dispatch --> Lobby["Lobby & Room: Zone / Room / Disconnect Cleanup"]
        Dispatch --> Game["Match Relay: FIL_MsgSendRq / FIL_PieceDownRq"]
    end

    subgraph StorageLayer["Storage & State Layer"]
        Auth --> Mysql["CMysql (MySQL PlayHall.t_user)"]
        Auth --> UserMap["m_mapIdToUserInfo & m_mapSockfdToId"]
        Lobby --> UserMap
        Lobby --> RoomList["m_roomUserList[1..120] (Mutex Protected)"]
        Game --> RoomList
        Game --> UserMap
    end

    LogicLayer -->|"SendData (MSG_NOSIGNAL)"| Epoll
```

### Module Responsibilities

- **`TcpKernel`**: Singleton orchestrator that initializes `CMysql`, `Block_Epoll_Net`, and `CLogic`, reads environment overrides for DB credentials, and dispatches incoming packets via `m_NetPackMap`.
- **`Block_Epoll_Net`**: Manages `listenfd` and client sockets in `epoll`. Uses `EPOLLONESHOT` to serialize reads per socket, validates packet sizes (`<= 64 KB`), and notifies `CLogic` via `close_callback` whenever a peer disconnects.
- **`thread_pool`**: Circular-queue producer-consumer pool with detached worker threads (`Custom`) and a `Manager` thread that scales workers dynamically based on queue backlog and busy ratio.
- **`CLogic`**: Handles registration/login, zone membership, 120 rooms (room IDs `1..120`, 2 active players per room: `_host` and `_player`), room broadcasts, and unexpected disconnect cleanup.
- **`CMysql`**: Wraps `libmysqlclient` with mutex serialization, `utf8mb4` charset, automatic reconnect on idle timeout (`2006`/`2013`), NULL-safe row reads, and `mysql_real_escape_string` escaping.

---

## ⚙️ Runtime Logic & Wire Protocol

### Startup Flow

1. `main()` ignores `SIGPIPE`, parses optional port argument `argv[1]` (default `8000`), and calls `TcpKernel::GetInstance()->Open(port)`.
2. `TcpKernel::Open()` seeds RNG, connects to MySQL (reading `DB_HOST` / `DB_USER` / `DB_PWD` / `DB_NAME` with fallback to `packdef.h`), starts the thread pool and epoll listener, and registers protocol handlers.
3. `TcpKernel::EventLoop()` enters `epoll_wait` to process incoming connections, frames, and disconnects continuously.

### Binary Frame Format

```text
+------------------+--------------------+-----------------------------+
|  4 bytes (int)   |  4 bytes (int)     |     N - 4 bytes             |
|  packsize (nlen) |  PackType (ID)     |     Struct Payload Fields   |
+------------------+--------------------+-----------------------------+
|<-- Frame Len --->|<------------- Packet Struct (nlen) ------------->|
```

### Protocol Reference (`_DEF_PACK_BASE = 10000`)

| Pack ID | Macro | Struct | Dir | Description |
| --- | --- | --- | --- | --- |
| 10000 | `_DEF_PACK_REGISTER_RQ` | `STRU_REGISTER_RQ` | C -> S | Register request (`tel`, `name`, `password`) |
| 10001 | `_DEF_PACK_REGISTER_RS` | `STRU_REGISTER_RS` | S -> C | Register result (`tel_is_exist` / `register_success` / `name_is_exist` / `register_fail`) |
| 10002 | `_DEF_PACK_LOGIN_RQ` | `STRU_LOGIN_RQ` | C -> S | Login request (`tel`, `password`) |
| 10003 | `_DEF_PACK_LOGIN_RS` | `STRU_LOGIN_RS` | S -> C | Login result (`userid`, `name`) |
| 10004 | `DEF_PACK_JOIN_ZONE` | `STRU_JOIN_ZONE` | C -> S | Enter game zone (`Five_in_Line = 0x10`, `E_L_S`, `D_D_Z`) |
| 10005 | `DEF_PACK_LEAVE_ZONE` | `STRU_LEAVE_ZONE` | C -> S | Leave current game zone |
| 10006 | `DEF_JOIN_ROOM_RQ` | `STRU_JOIN_ROOM_RQ` | C -> S | Request to join room `1..120` |
| 10007 | `DEF_JOIN_ROOM_RS` | `STRU_JOIN_ROOM_RS` | S -> C | Join result & assigned role (`_host` / `_player`) |
| 10008 | `DEF_ROOM_MEMBER` | `STRU_ROOM_MEMBER` | S -> C | Bidirectional room member info sync |
| 10009 | `DEF_LEAVE_ROOM_RQ` | `STRU_LEAVE_ROOM_RQ` | C <-> S | Leave room (host leaving dissolves the room) |
| 10010 | `DEF_ZONE_ROOM_INFO` | `STRU_ZONE_ROOM_INFO` | S -> C | Occupancy array for rooms `1..120` |
| 10011 | `DEF_ZONE_INFO_RQ` | `STRU_ZONE_INFO_RQ` | C -> S | Query room occupancy in a zone |
| 10012 | `DEF_FIL_ROOM_READY` | `STRU_FIL_RQ` | C <-> S | Gomoku: player ready (relayed to room) |
| 10013 | `DEF_FIL_GAME_START` | `STRU_FIL_RQ` | C <-> S | Gomoku: start match (relayed to room) |
| 10014 | `DEF_FIL_AI_BEGIN` | `STRU_FIL_RQ` | C <-> S | Gomoku: enable auto-play / AI hosting |
| 10015 | `DEF_FIL_AI_END` | `STRU_FIL_RQ` | C <-> S | Gomoku: disable auto-play / AI hosting |
| 10016 | `DEF_FIL_DISCARD_THIS` | `STRU_FIL_RQ` | C <-> S | Gomoku: pass current turn |
| 10017 | `DEF_FIL_SURREND` | `STRU_FIL_RQ` | C <-> S | Gomoku: surrender |
| 10018 | `DEF_FIL_PIECEDOWN` | `STRU_FIL_PIECEDOWN` | C <-> S | Gomoku: place stone at `(x, y)` with `color` |
| 10019 | `DEF_FIL_WIN` | `STRU_FIL_RQ` | C <-> S | Gomoku: match victory notification |

### Typical Match Sequence

```mermaid
sequenceDiagram
    participant P1 as Player A (Host)
    participant S as PlayHallServer
    participant P2 as Player B (Challenger)

    P1->>S: _DEF_PACK_LOGIN_RQ
    S-->>P1: _DEF_PACK_LOGIN_RS (userid, name)
    P1->>S: DEF_PACK_JOIN_ZONE (Five_in_Line)
    P1->>S: DEF_ZONE_INFO_RQ
    S-->>P1: DEF_ZONE_ROOM_INFO (roomInfo[1..120])

    P1->>S: DEF_JOIN_ROOM_RQ (roomid=1)
    S-->>P1: DEF_JOIN_ROOM_RS (_host, result=1)
    S-->>P1: DEF_ROOM_MEMBER (Player A)

    P2->>S: DEF_JOIN_ROOM_RQ (roomid=1)
    S-->>P2: DEF_JOIN_ROOM_RS (_player, result=1)
    S-->>P2: DEF_ROOM_MEMBER (Player A & Player B)
    S-->>P1: DEF_ROOM_MEMBER (Player B)

    P1->>S: DEF_FIL_ROOM_READY / DEF_FIL_GAME_START
    S-->>P1: Relay to room members
    S-->>P2: Relay to room members

    P1->>S: DEF_FIL_PIECEDOWN (x, y, color)
    S-->>P1: Relay move
    S-->>P2: Relay move

    P1->>S: DEF_LEAVE_ROOM_RQ (or unexpected disconnect)
    S-->>P2: Forward leave notification & clear room
```

---

## 🚀 Quick Start (Linux)

### 1. Install Dependencies

- **Ubuntu / Debian**
  ```bash
  sudo apt update
  sudo apt install -y g++ make libmysqlclient-dev mysql-server
  ```
- **CentOS / Rocky / AlmaLinux**
  ```bash
  sudo dnf install -y gcc-c++ make mysql-devel mysql-server
  ```

### 2. Initialize MySQL Database

Import the bundled schema [sql/init.sql](./sql/init.sql) to create `PlayHall` and `t_user`:

```bash
mysql -u root -p < sql/init.sql
```

### 3. Build & Run

Configure database credentials via environment variables (recommended in production; falls back to defaults in `include/packdef.h` if unset):

| Variable | Description | Fallback Default |
| --- | --- | --- |
| `DB_HOST` | MySQL host | `localhost` |
| `DB_USER` | MySQL username | `root` |
| `DB_PWD` | MySQL password | `12345` |
| `DB_NAME` | Database name | `PlayHall` |

```bash
cd src
make
DB_HOST=127.0.0.1 DB_USER=root DB_PWD=your_password DB_NAME=PlayHall ./server 8000
```

- Port argument is optional and defaults to `8000`.
- Remember to open the target TCP port in your cloud security group / firewall before exposing to external clients.

---

## 📚 Documentation & License

- [README_CN.md](./README_CN.md) — 简体中文说明文档
- [doc/OPTIMIZATION.md](./doc/OPTIMIZATION.md) — Code audit findings, fix rationale, and optimization changelog
- [doc/DEPLOYMENT.md](./doc/DEPLOYMENT.md) — Cloud server deployment record, troubleshooting, and maintenance guide
- Released under the [MIT License](./LICENSE) — Copyright © 2026 JsSun
