# 服务端代码审查与优化记录

本文档记录 `PROJECT_Five_in_a_Row_SERVER` 的代码审查问题清单、修复原因、落地改动以及变更历史。

- **审查与修复日期**：2026-12-28
- **兼容原则**：所有修复**严格保持 `include/packdef.h` 中现有协议号与协议结构体二进制布局不变**，确保与现有客户端完全兼容。
- **严重程度说明**：
  - `[严重]`：上线必崩、功能直接失效或数据异常，部署前**必须修复**。
  - `[高危]`：并发竞态、资源泄漏、安全漏洞或异常断线卡死，**强烈建议修复**。
  - `[细节]`：代码健壮性、可维护性与工程构建优化项。

---

## 一、修复进度总览

| 优先级 | 目标 | 状态 | 涵盖范围 |
| --- | --- | --- | --- |
| **P0（上线阻断）** | 消除必崩 Bug 与核心逻辑错误 | 已完成 | SQL 拼写错误、注册失败误报、包长校验与断包处理、屏蔽 `SIGPIPE`、`JoinRoomRq` 逻辑修复、`Open()` 失败检查、MySQL 内存泄漏与建连顺序、换行符转 LF |
| **P1（稳定与安全）** | 消除多线程竞态、掉线占坑与安全隐患 | 已完成 | 房间列表全面加锁、客户端异常掉线清理、SQL 转义防注入、智能指针防悬垂指针、线程池 `if_thread_alive`/detach/缩容修复、包长完整性校验 |
| **P2（工程与部署）** | 提升可部署性与运维体验 | 已完成 | 数据库配置支持环境变量、新增 `sql/init.sql` 建表脚本、修复 Makefile 头文件依赖与 `sudo`、新增 `.gitattributes` |

---

## 二、按文件分类的问题清单与修复原因

### 1. `src/clogic.cpp` & `include/clogic.h`

- [x] **`[严重]` 注册查重 SQL 拼写错误（`form` -> `from`）**
  - **修复原因**：原代码 `select tel form t_user` 和 `select name form t_user` 存在 SQL 语法错误，导致查询必定失败、`lstRes` 始终为空，手机号和昵称查重完全形同虚设。
  - **修复方式**：修正为标准 `select ... from t_user`，并显式校验 `SelectMysql` 返回值；若数据库查询异常则直接返回失败，避免跳过查重直接插库。

- [x] **`[严重]` 注册入库失败仍返回 `register_success`**
  - **修复原因**：原代码在执行 `UpdataMysql` 前就先把 `rs.result` 设为 `register_success`，并发冲突或数据库异常导致 `INSERT` 失败时仅打印日志，客户端仍会误报“注册成功”，随后登录却提示用户不存在。
  - **修复方式**：在 `include/packdef.h` 新增 `register_fail (3)`（不改变结构体布局），`rs.result` 默认初始化为 `register_fail`，仅在 `UpdataMysql` 返回成功时才设为 `register_success`；同时将 SQL 改为标准 `values(...)`。

- [x] **`[严重]` 房间满员加入失败仍广播 `STRU_ROOM_MEMBER`**
  - **修复原因**：房间已有 2 人时虽然设置了 `rs.result = 0`，但后续只判断 `if (tmplist.size() > 0)`，导致第 3 个加入失败的玩家依然与房内 2 人互发成员同步包，破坏房内状态。
  - **修复方式**：条件收紧为 `if (rs.result == 1 && !tmplist.empty())`，仅在成功加入房间后才同步成员信息。

- [x] **`[严重]` 房主身份判断逻辑错误（`flag` 永远为 `false`）**
  - **修复原因**：原代码在 `if (!flag)` 分支内又写了 `flag = false;`，导致循环中每次判断都进入该分支，房内所有玩家身份都被错误标成 `_host`。
  - **修复方式**：改用语义清晰的 `bool isFirst = true;`，首个成员设为 `_host` 后立即置 `isFirst = false`，后续成员正确标为 `_player`。

- [x] **`[严重]` `roomid` 未做越界校验**
  - **修复原因**：`m_roomUserList` 长度为 121（合法房间号 `1~120`），`JoinRoomRq`、`LeaveRoomRq`、`FIL_MsgSendRq`、`FIL_PieceDownRq` 直接用 `rq->roomid` 下标访问，一旦收到 `roomid <= 0` 或 `>= 121` 的异常包会直接内存越界崩溃。
  - **修复方式**：新增 `CLogic::IsValidRoomId(int roomid)` 校验 `1 <= roomid < m_roomUserList.size()`，所有涉及房间数组访问的入口统一拦截非法 `roomid`。

- [x] **`[高危]` 房间列表多线程未全面加锁（竞态崩溃）**
  - **修复原因**：`LeaveRoomRq` 先无锁遍历 `m_roomUserList[rq->roomid]` 才加锁，`ZoneInfoRq`、`FIL_MsgSendRq`、`FIL_PieceDownRq` 完全未加 `m_roomListMutex`。线程池多线程并发读写同一 `std::list` 会导致迭代器失效甚至段错误。
  - **修复方式**：所有访问或修改 `m_roomUserList` 的位置统一加 `m_roomListMutex`，将目标用户列表拷贝至局部变量 `tmplist` 后立即解锁，再在锁外执行网络发包（避免持锁 I/O 阻塞其他房间）。

- [x] **`[高危]` SQL 注入与网络字符串未封尾风险**
  - **修复原因**：客户端发来的定长 `char[_MAX_SIZE]` 数组若未带 `'\0'`，直接 `sprintf` 拼接进 SQL 会造成越界读和缓冲区风险；同时未转义单引号等特殊字符会引发 SQL 注入或带引号昵称报错。
  - **修复方式**：统一通过 `CMysql::EscapeString(src, _MAX_SIZE)`（内部用 `strnlen` 截断并调用 `mysql_real_escape_string` 转义）处理所有 SQL 参数，并将 `sprintf` 替换为 `snprintf`；登录密码校验亦改用 `strnlen` 构造 `std::string` 比较。

- [x] **`[高危]` 未防重复加入、未维护 `m_roomid`、客户端异常掉线不清理房间**
  - **修复原因**：同一用户重复发送进房包会占满房间两个位置；玩家直接关窗口或断网时只关闭了 socket，服务端未清理 `m_roomUserList` 与在线映射，导致房间永久占坑、房主卡死。
  - **修复方式**：
    1. `JoinRoomRq` 增加防重检查，进房成功时更新 `UserInfo::m_roomid`，退房时复位为 `0`；
    2. 新增 `m_mapSockfdToId` 反向映射及 `CLogic::OnClientDisconnect(sock_fd)`、`RemoveUserFromRoom(...)`，客户端异常断连时自动移除房间占位并向房内对手补发 `STRU_LEAVE_ROOM_RQ`。

- [x] **`[高危]` 顶号直接 `delete info` 存在悬垂指针（UAF）风险**
  - **修复原因**：原 `m_mapIdToUserInfo` 存储裸指针 `UserInfo*`，`LoginRq` 顶号时直接 `erase` 并 `delete info`，若其他工作线程刚通过 `find` 拿到该指针正在发包会触发 Use-After-Free 崩溃；且未清理旧连接所在的房间。
  - **修复方式**：将 `m_mapIdToUserInfo` 升级为 `MyMap<int, std::shared_ptr<UserInfo>>`，依靠引用计数自动安全释放内存；顶号时同步清理旧会话所在房间与旧 `sockfd` 映射。

- [x] **`[细节]` 各业务处理函数缺少包长校验 & 互斥锁未销毁**
  - **修复原因**：直接将 `szbuf` 强转为目标结构体指针存在短包越界读风险；`m_roomListMutex` 缺少析构销毁。
  - **修复方式**：在所有 `Rq` 处理函数入口增加 `if (nlen < (int)sizeof(STRU_...)) return;`，并补充 `~CLogic()` 销毁 `m_roomListMutex`。

---

### 2. `src/block_epoll_net.cpp` & `include/block_epoll_net.h`

- [x] **`[严重]` `recv_task` 未校验包长且未处理包头拆包**
  - **修复原因**：单次 `read` 4 字节包头在弱网下可能只读到部分字节；且未校验 `nPackSize` 上下限，部署到公网后只要被 HTTP 扫描器发来 `GET `，包长会被解析为约 542MB，`new char[nPackSize]` 直接抛未捕获 `std::bad_alloc` 导致整个服务端进程崩溃。
  - **修复方式**：新增 `recvAll()` 循环读满 4 字节包头；校验 `sizeof(PackType) <= nPackSize <= _DEF_MAX_PACK_SIZE`（64KB），非法立即断开；分配缓冲区使用 `new (std::nothrow)` 防止异常穿透终止进程。

- [x] **`[严重]` 包体读取中途断连仍投递残缺数据**
  - **修复原因**：原代码内层 `while (nPackSize)` 在 `recv <= 0` 时仅 `break` 出内层循环，随后未释放 `pSzBuf`，仍将其投递给 `Buffer_Deal` 并重新挂回 epoll，导致业务层处理半包脏数据。
  - **修复方式**：包体同样通过 `recvAll()` 读取，一旦失败立即 `delete[] pSzBuf` 并跳出外层 `do..while(0)`，进入统一断连回收流程。

- [x] **`[严重]` `SendData` 未防 `SIGPIPE` 且未循环发完**
  - **修复原因**：对端关闭连接后调用 `send(..., 0)` 会触发 `SIGPIPE` 杀死进程；单次 `send` 在内核发送缓冲区紧张时可能只发出部分字节，导致后续协议帧错位。
  - **修复方式**：校验 `fd > 0 && szbuf != NULL && nlen > 0`，采用循环 `send(..., MSG_NOSIGNAL)`（处理 `EINTR`）确保整个数据包完整发出。

- [x] **`[高危]` 断连未通知业务层 & `EventLoop` 漏检 `EPOLLERR | EPOLLHUP`**
  - **修复原因**：客户端断开后网络层未通知 `CLogic` 清理房间与在线表；且 `EventLoop` 仅检测 `EPOLLIN`，某些异常断连事件可能仅上报 `EPOLLERR | EPOLLHUP`。
  - **修复方式**：`InitNet` 新增可选断线回调 `close_callback`，`recv_task` 回收完 `fd` 和 `ev` 后立即回调业务层；`EventLoop` 改为检测 `EPOLLIN | EPOLLERR | EPOLLHUP`。

- [x] **`[细节]` 发送缓冲区误调两次 `setRecvBufSize`、重复头文件、析构资源回收**
  - **修复原因**：`accept_event` 连续调用两次 `setRecvBufSize` 遗漏了发送缓冲区配置；`block_epoll_net.h` 重复包含 `<stdio.h>`；`MyMap` 与 `Block_Epoll_Net` 缺少构造初始化与析构资源释放。
  - **修复方式**：第二处改为 `setSendBufSize(clientfd)`；去重头文件；为 `MyMap` 补充 `~MyMap()` 销毁互斥锁，为 `Block_Epoll_Net` 补充成员初始化列表与析构清理逻辑，并消除 `epollout_event` 未使用参数告警。

---

### 3. `src/Mysql.cpp` & `include/Mysql.h`

- [x] **`[严重]` `mysql_set_character_set` 调用时机错误**
  - **修复原因**：在 `mysql_real_connect` 建连之前调用 `mysql_set_character_set`，此时连接尚未建立，字符集设置无效甚至在某些驱动版本异常；且建连失败没有输出 `mysql_error(conn)`，排查困难。
  - **修复方式**：建连前改用 `mysql_options(conn, MYSQL_SET_CHARSET_NAME, "utf8mb4")` 及 `MYSQL_OPT_CONNECT_TIMEOUT`，建连成功后再调用 `mysql_set_character_set(conn, "utf8mb4")`；失败时向 `stderr` 打印具体 `mysql_error(conn)`。

- [x] **`[严重]` `SelectMysql` 未释放结果集导致持续内存泄漏**
  - **修复原因**：每次查询调用 `mysql_store_result(conn)` 分配了结果集内存，但从未调用 `mysql_free_result(results)`，服务长期运行会持续涨内存。
  - **修复方式**：遍历完 `MYSQL_ROW` 后立即调用 `mysql_free_result(results);`。

- [x] **`[严重]` 数据库 `NULL` 字段导致段错误**
  - **修复原因**：`lst.push_back(record[i])` 当某列为 `NULL` 时会以 `nullptr` 构造 `std::string`，触发未定义行为直接崩溃。
  - **修复方式**：改为 `lst.push_back(record[i] ? record[i] : "");`。

- [x] **`[高危]` 单连接闲置 8 小时超时断连未自动重连**
  - **修复原因**：MySQL 默认 `wait_timeout` 为 8 小时，服务端夜间无请求时连接会被断开，后续登录/注册报 `MySQL server has gone away` 且无法自愈。
  - **修复方式**：在 `CMysql` 中保存连接参数，新增 `EnsureConnected()`，每次执行 SQL 前通过 `mysql_ping(conn)` 检测连接活性，失效或遇到错误码 `2006`/`2013` 时自动重连并重试一次查询。

- [x] **`[高危]` 缺少 SQL 转义接口 & 互斥锁生命周期管理**
  - **修复原因**：业务层无法对用户输入进行安全转义；且原 `pthread_mutex_init` 写在 `ConnectMysql` 内，建连失败或重连时存在锁初始化问题。
  - **修复方式**：新增 `EscapeString(const char* src, size_t maxLen)`；将 `pthread_mutex_init` / `pthread_mutex_destroy` 移入 `CMysql` 构造与析构函数中。

- [x] **`[细节]` `include/Mysql.h` 注释与返回值不符**
  - **修复原因**：原注释写“成功返回 0，失败返回非 0”，但代码与调用方均按 `TRUE(1)` 成功、`FALSE(0)` 失败约定，容易误导维护者。
  - **修复方式**：保持返回值兼容现有调用逻辑，修正头文件注释说明。

---

### 4. `src/main.cpp`

- [x] **`[严重]` 未屏蔽 `SIGPIPE` 信号**
  - **修复原因**：Linux 下向已断开客户端写 socket 触发的 `SIGPIPE` 默认动作是终止进程，线上极易静默退出。
  - **修复方式**：在 `main()` 入口首行添加 `signal(SIGPIPE, SIG_IGN);`。

- [x] **`[严重]` 未检查 `pKernel->Open(port)` 返回值 & 端口合法性**
  - **修复原因**：当数据库连不上或端口被占用导致 `Open()` 返回 `FALSE` 时，原代码未拦截而继续调用 `EventLoop()`，直接访问未初始化的 `m_tcp` 触发段错误。
  - **修复方式**：检查命令行端口范围（`1~65535`），并在 `!pKernel->Open(port)` 时打印错误直接返回 `-1` 退出。

---

### 5. `src/TCPKernel.cpp` & `include/TCPKernel.h`

- [x] **`[严重]` 指针成员未初始化为 `NULL`**
  - **修复原因**：`m_sql`、`m_tcp`、`m_logic` 在构造函数中未初始化，若 `Open()` 中途失败退出，`~TcpKernel()` 释放 `m_logic` 会踩野指针崩溃。
  - **修复方式**：构造函数初始化列表统一置为 `NULL` 并清空 `m_NetPackMap`，析构函数按依赖逆序安全释放 `m_logic`、`m_tcp`、`m_sql`。

- [x] **`[高危]` `DealData` 未校验空指针和最小包长**
  - **修复原因**：未判断 `szbuf != NULL && nlen >= (int)sizeof(PackType)` 就直接解引用 `*(PackType*)szbuf`。
  - **修复方式**：在 `DealData` 入口补充空指针、最小长度及 `m_logic` 非空校验；同时新增 `DealClose` 桥接网络层断线回调到 `CLogic::OnClientDisconnect`。

- [x] **`[细节]` `Close()` 未判空 & 支持环境变量注入数据库配置**
  - **修复原因**：`Close()` 直接解引用 `m_sql`；且数据库连接信息硬编码在头文件中，部署不同环境需重新改源码编译。
  - **修复方式**：`Close()` 增加判空保护；`Open()` 优先读取环境变量 `DB_HOST`、`DB_USER`、`DB_PWD`、`DB_NAME`，未配置时回退到 `packdef.h` 默认宏。

---

### 6. `src/Thread_pool.cpp` & `include/Thread_pool.h`

- [x] **`[高危]` `if_thread_alive` 永远返回 `TRUE`**
  - **修复原因**：`pthread_kill(tid, 0)` 失败时直接返回错误码 `ESRCH`（正整数），并不会返回 `-1` 也不修改 `errno`，导致存活检查恒为真，无法回收已退出线程槽位。
  - **修复方式**：改为判断 `tid != 0 && pthread_kill(tid, 0) != ESRCH`。

- [x] **`[高危]` 工作线程未 detach 导致线程栈泄漏**
  - **修复原因**：工作线程默认 joinable，退出后从未 `pthread_join`，每次缩容退出都会遗留僵尸线程资源（Linux 默认每线程 8MB 虚拟栈）。
  - **修复方式**：创建工作线程时统一通过 `pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED)` 设为分离态，退出即由内核自动回收。

- [x] **`[高危]` 线程缩容逻辑实际不生效**
  - **修复原因**：`Custom()` 中的等待条件 `while (p->queue_cur == 0 && p->thread_shutdown)` 未考虑 `thread_wait`，管理线程唤醒空闲线程准备缩容时，线程醒来后又重新睡回 `pthread_cond_wait`。
  - **修复方式**：条件修正为 `while (p->queue_cur == 0 && p->thread_shutdown && !(p->thread_wait > 0 && p->thread_alive > p->thread_min))`，并在出循环后校验 `queue_cur == 0` 避免空队列误取任务。

- [x] **`[细节]` `Manager()` 边界问题与 `pool_destroy()` 未实现**
  - **修复原因**：`int add = 0;` 未使用产生编译告警；扩容循环未校验 `p->thread_alive < p->thread_max` 上限；`alive == 0` 时存在浮点除零风险；`pool_destroy()` 仅声明未实现。
  - **修复方式**：清理未使用变量，增加 `alive > 0` 与扩容上限保护，缩容人数限制在 `thread_alive - thread_min` 内，改为 1 秒分段休眠以便优雅退出，并完整实现 `pool_destroy()` 及 `~STRU_POOL_T()`。

---

### 7. `include/packdef.h`、`src/makefile` 与部署配套文件

- [x] **`[严重]` 全仓库 `CRLF` 换行符转为 `LF`**
  - **修复原因**：Windows `CRLF` 换行符上传至 Linux 后，`makefile` 变量与命令末尾携带 `\r` 极易导致 `make` 报错。
  - **修复方式**：将仓库内全部源码、头文件、Makefile、SQL 与文档统一转换为 `LF`，并新增 `.gitattributes` 锁定后续提交为 `eol=lf`。

- [x] **`[细节]` 修复 `src/makefile` 的 `sudo` 依赖与头文件增量编译问题**
  - **修复原因**：`RM=sudo rm -rf` 导致普通用户 `make clean` 触发提权；`%.o: %.cpp` 未追踪 `../include/*.h` 依赖，修改头文件后 `make` 不会重编受影响的 `.o` 文件。
  - **修复方式**：改为 `RM=rm -rf`，增加 `HFILE=$(wildcard $(INCLUDE_PATH)/*.h)` 依赖及 `.PHONY` 声明。

- [x] **`[部署必备]` 新增数据库初始化脚本 `sql/init.sql`**
  - **修复原因**：原仓库缺少建库建表 SQL，在新服务器上部署容易因字段名、长度或唯一约束不一致导致运行时报错。
  - **修复方式**：新增 `sql/init.sql`，规范创建 `PlayHall` 库及 `t_user(id, tel, password, name)` 表（含 `uk_tel`、`uk_name` 唯一索引与 `utf8mb4` 字符集）。

---

## 三、优化变更记录（Changelog）

| 日期 | 阶段 | 涉及文件 | 变更摘要 | 验证状态 |
| --- | --- | --- | --- | --- |
| 2026-12-28 | 代码审查 | 全仓库 | 完成全量源码走查，按文件整理严重/高危/细节问题清单并建立本文档 | 已完成 |
| 2026-12-28 | 全面修复（P0 + P1 + P2） | `include/*.h`、`src/*.cpp`、`src/makefile`、`sql/init.sql`、`.gitattributes` | 修复全部严重、高危及细节问题：SQL 查重与防注入、MySQL 重连与防泄漏、包长与断包校验、防 `SIGPIPE`、房间加锁与掉线清理、`shared_ptr` 防 UAF、线程池修复、环境变量配置、Makefile 与 LF 规范化、补全建表 SQL | 已在腾讯云新加坡 Ubuntu 编译上线并完成公网协议实测 |
| 2026-12-29 | 远程部署与运维文档化 | `doc/DEPLOYMENT.md`、`README.md`、`README_CN.md` | 记录腾讯云新加坡 Lighthouse Ubuntu 完整部署过程、防火墙排错、MySQL 专用账号配置与 `update.sh` 运维方案 | 已验证通过 |
