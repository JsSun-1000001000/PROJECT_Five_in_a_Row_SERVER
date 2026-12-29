# 云服务器部署与运维记录

本文档记录 `PROJECT_Five_in_a_Row_SERVER`（`PlayHallServer`）在腾讯云新加坡轻量应用服务器（Ubuntu）上的完整部署流程、实测验收结果、日常维护脚本以及部署期间遇到的问题与解决方法。

- **部署日期**：2026-12-29
- **服务器环境**：腾讯云轻量应用服务器（Lighthouse，新加坡节点）、Ubuntu Linux、TAT / OrcaTerm 网页终端
- **部署路径**：`/S_server_playhall`
- **服务端口**：`TCP 8000`（`systemd` 服务名：`playhall.service`）

---

## 一、完整部署过程

### 1. 安装编译环境与 MySQL 依赖

```bash
sudo apt update
sudo apt install -y g++ make git libmysqlclient-dev mysql-server
sudo systemctl enable --now mysql
```

### 2. 拉取仓库并编译服务端

```bash
sudo git clone https://github.com/JsSun-1000001000/PROJECT_Five_in_a_Row_SERVER.git /S_server_playhall
cd /S_server_playhall/src
sudo make
```

编译无报错，生成可执行文件 `/S_server_playhall/src/server`。

### 3. 初始化数据库与创建专用账号

导入建表脚本并创建仅拥有 `PlayHall.*` 权限的专用账号（替换 `<YOUR_DB_PASSWORD>` 为实际强密码）：

```bash
sudo mysql < /S_server_playhall/sql/init.sql

sudo mysql -e "
CREATE USER IF NOT EXISTS 'playhall'@'localhost' IDENTIFIED BY '<YOUR_DB_PASSWORD>';
CREATE USER IF NOT EXISTS 'playhall'@'127.0.0.1' IDENTIFIED BY '<YOUR_DB_PASSWORD>';
GRANT ALL PRIVILEGES ON PlayHall.* TO 'playhall'@'localhost';
GRANT ALL PRIVILEGES ON PlayHall.* TO 'playhall'@'127.0.0.1';
FLUSH PRIVILEGES;
"
```

### 4. 配置 `systemd` 后台常驻与开机自启

通过环境变量注入数据库配置（避免写死在源码中），并限制 service 文件权限为 `600`：

```bash
sudo tee /etc/systemd/system/playhall.service > /dev/null <<'EOF'
[Unit]
Description=PlayHall Five-in-a-Row Game Server
After=network.target mysql.service
Wants=mysql.service

[Service]
Type=simple
WorkingDirectory=/S_server_playhall/src
Environment="DB_HOST=127.0.0.1"
Environment="DB_USER=playhall"
Environment="DB_PWD=<YOUR_DB_PASSWORD>"
Environment="DB_NAME=PlayHall"
ExecStart=/S_server_playhall/src/server 8000
Restart=always
RestartSec=3
LimitNOFILE=65535

[Install]
WantedBy=multi-user.target
EOF

sudo chmod 600 /etc/systemd/system/playhall.service
sudo systemctl daemon-reload
sudo systemctl enable --now playhall
```

### 5. 配置双层防火墙（系统 `ufw` + 腾讯云控制台）

1. **开启 Ubuntu 系统防火墙 `ufw`**（先放行 SSH 与 `8000`，不对外开放 MySQL `3306`）：
   ```bash
   sudo ufw default deny incoming
   sudo ufw default allow outgoing
   sudo ufw allow 22/tcp comment 'SSH'
   sudo ufw allow 8000/tcp comment 'PlayHall Five-in-a-Row Server'
   sudo ufw enable
   sudo ufw status numbered
   ```
2. **腾讯云轻量应用服务器控制台放行**：
   - 进入实例详情 → **防火墙** → **添加规则**
   - 配置：`来源 0.0.0.0/0` | `协议 TCP` | `端口 8000` | `策略 允许`

### 6. 端到端验收结果

1. **服务器内部检查**：
   - `sudo systemctl status playhall --no-pager`：状态 `active (running)`，日志确认 `MySql Connect Success... (host=127.0.0.1, db=PlayHall)`、`port:8000`，共 12 个线程（主线程 + 管理线程 + 10 个初始工作线程），内存占用约 `3.2MB`。
   - `sudo ss -tlnp | grep 8000`：确认 `server` 监听在 `0.0.0.0:8000`。
   - `sudo ufw status numbered`：确认 `22/tcp` 与 `8000/tcp` 均已 `ALLOW IN`。
2. **公网 TCP 与协议实测**（从本地 Windows 直连 `<YOUR_SERVER_IP>:8000`）：
   - TCP 握手成功，新加坡公网 RTT 约 `48 ms`。
   - 发送五子棋专区查询包 `DEF_ZONE_INFO_RQ`（`type = 10011`，`zoneid = 16`，长度 `8` 字节），服务端准确返回 `DEF_ZONE_ROOM_INFO`（`type = 10010`，`zoneid = 16`，包体长度 `492` 字节 = `4 + 4 + 121 × 4`），验证网络层、线程池、协议分发与业务回包全链路正常。

---

## 二、部署与运维中遇到的问题及解决方法

### 问题 1：服务已启动且系统 `ufw` 已放行，但公网访问 `8000` 端口超时（`TIMEOUT`）

- **现象**：本地测试连接 `<YOUR_SERVER_IP>:8000` 在 5 秒内无响应并超时（注意是超时而非 `Connection refused`）。
- **排查过程**：
  1. 在服务器内检查 `systemctl status playhall`、`ss -tlnp | grep 8000`、`ufw status numbered`，三项均正常；
  2. 在本地对比探测同一台机器的 `22` 端口与 `8000` 端口：结果 `22` 端口 `OPEN (41ms)`、`8000` 端口 `TIMEOUT`；
  3. 由此排除本机网络及 Ubuntu 系统内部问题，100% 定位到是**云厂商外层防火墙未放行 `8000`**。
- **解决方法**：登录腾讯云控制台，在对应轻量应用服务器（Lighthouse）实例的 **防火墙** 中添加 `TCP:8000` 允许入站规则；规则生效后重测，TCP 与协议收发立即通过。
- **经验总结**：
  - 连接**超时（TIMEOUT）**通常意味着数据包被防火墙丢弃；
  - 连接**秒拒（Connection refused）**则说明防火墙已通，但目标进程未启动或仅绑定了 `127.0.0.1`。

### 问题 2：Ubuntu MySQL 默认 `root` 认证机制导致应用密码连库失败风险

- **原因**：Ubuntu 通过 `apt` 安装 `mysql-server` 后，`root@localhost` 默认采用 `auth_socket` 插件认证，仅允许系统 `root` 通过本地 socket 免密登录，C++ 服务端使用密码调用 `mysql_real_connect` 会触发 `Access denied`。
- **解决方法**：不直接使用 `root` 连接，通过 `sudo mysql` 创建专用数据库账号 `'playhall'@'localhost'` 与 `'playhall'@'127.0.0.1'`，仅授予 `PlayHall.*` 最小必要权限，并在 `playhall.service` 中通过环境变量注入密码（同时保持 `3306` 不对公网开放）。

### 问题 3：启用 `ufw` 防火墙时的 SSH 锁死风险

- **原因**：Ubuntu 初始 `ufw` 为 `inactive`，如果直接设置默认拒绝入站并启用，忘记提前放行 `22/tcp` 会导致 SSH 被阻断。
- **解决方法**：先用 `sudo ss -tlnp` 核对现有监听端口，严格按顺序执行 `default deny incoming` → `default allow outgoing`（保证 TAT、apt、git 正常出网）→ `ufw allow 22/tcp` → `ufw allow 8000/tcp` → 最后再执行 `ufw enable`。

### 问题 4：线上热更新重编二进制可能触发 `Text file busy`

- **原因**：Linux 内核禁止在程序运行时直接以覆盖写模式修改原可执行文件（`g++ ... -o server` 会报 `cannot open output file server: Text file busy`），且直接先停服再编译若遇到编译失败会导致业务长时间中断。
- **解决方法**：编写一键更新脚本 `/S_server_playhall/update.sh`，在 `make` 前先备份并删除原 `server` 目录项（Linux 下 `rm` 正在运行的二进制文件不影响旧进程继续使用原 inode），编译通过后再 `systemctl restart playhall` 瞬间切换；若编译失败则自动恢复 `server.bak` 且不重启线上进程。

### 问题 5：自定义部署路径 `/S_server_playhall` 与默认文档路径差异

- **原因**：云端实际部署在 `/S_server_playhall`，可能直接克隆到该目录或套了一层 `PROJECT_Five_in_a_Row_SERVER`。
- **解决方法**：在 `update.sh` 中增加路径自动检测逻辑（同时兼容 `/S_server_playhall/src` 与 `/S_server_playhall/PROJECT_Five_in_a_Row_SERVER/src`），并同步调整 `playhall.service` 中的 `WorkingDirectory` 和 `ExecStart`。

---

## 三、后续运维与一键更新脚本

### 1. 一键更新脚本（`/S_server_playhall/update.sh`）

```bash
#!/usr/bin/env bash
set -e

if [ -d "/S_server_playhall/src" ]; then
    APP_DIR="/S_server_playhall"
elif [ -d "/S_server_playhall/PROJECT_Five_in_a_Row_SERVER/src" ]; then
    APP_DIR="/S_server_playhall/PROJECT_Five_in_a_Row_SERVER"
else
    echo "!!! 未找到 src 目录，请检查 /S_server_playhall 下的仓库路径 !!!"
    exit 1
fi

echo "==> 项目目录: ${APP_DIR}"
cd "${APP_DIR}"

echo "==> 1. 拉取最新代码..."
git pull origin main

cd "${APP_DIR}/src"

echo "==> 2. 备份当前运行中的二进制（用于失败回滚）..."
if [ -f server ]; then
    cp -f server server.bak
    rm -f server
fi

echo "==> 3. 编译新版本..."
if ! make; then
    echo "!!! 编译失败，自动恢复旧版本，线上服务未受影响 !!!"
    [ -f server.bak ] && mv -f server.bak server
    exit 1
fi

echo "==> 4. 重启 playhall 服务..."
systemctl restart playhall
sleep 1

echo "==> 5. 检查运行状态..."
systemctl status playhall --no-pager
ss -tlnp | grep 8000 || true
```

### 2. 日常运维速查

```bash
# 本地 push 后，云端一键更新上线
sudo /S_server_playhall/update.sh

# 查看服务状态与实时日志
sudo systemctl status playhall --no-pager
sudo journalctl -u playhall -n 50 --no-pager
sudo journalctl -u playhall -f

# 新版本异常时秒级回滚到上一版二进制
cd /S_server_playhall/src && sudo mv -f server.bak server && sudo systemctl restart playhall

# 修改表结构前备份数据库
sudo mysqldump PlayHall > ~/playhall_$(date +%F_%H%M).sql
```
