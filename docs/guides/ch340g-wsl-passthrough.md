# 双 CH340G USB-TTL 设备 WSL2 穿透与免 `chown` 联调手册

本文档用于规范 RoboEdge 在 **Windows 11 + WSL2 Ubuntu 26.04** 环境下对两块 WCH CH340G（`VID:PID = 1a86:7523`）USB 转串口模块的穿透挂载、权限持久化与物理环回测试流程，彻底避免每次插拔后重复查找 `BUSID` 和执行 `sudo chown / chmod`。

---

## 1. 为什么以前每次挂载都要“重新找口 + 转移所有权”？

1. **所有权反复失效的根因**：Linux 内核 `ch341` 驱动在每次接入串口时动态创建 `/dev/ttyUSB*`，默认属主与权限为 `root:dialout (0660)`。如果 WSL 用户未加入 `dialout` 组，手动 `sudo chown` 只对当前设备节点生效，拔插或重启后即失效。
2. **为什么不能用 `usbipd attach --hardware-id 1a86:7523`**：两块 CH340G 共享完全相同的 `VID:PID`，且廉价 CH340G 通常无唯一硬件序列号（`iSerial`）。换物理 USB 口时 `BUSID` 也会漂移，因此应通过解析 `usbipd state` JSON 动态筛选全部在线 `1a86:7523` 设备并按 `BUSID` 逐一穿透。

---

## 2. 一次性环境初始化（只需做一次，永久生效）

### 2.1 WSL2 侧：将当前用户加入 `dialout` 组（彻底告别 `chown`）

在 Windows PowerShell 中执行（或 WSL 内 `sudo usermod -aG dialout $USER`）：

```powershell
wsl -u root -e bash -c "usermod -aG dialout xertion"
```

验证新登录会话已带上 `dialout` 组：

```powershell
wsl -e bash -lc "id"
# 输出的 groups 中应包含 dialout
```

> 若旧终端窗口仍无权限，重开 WSL 会话（必要时执行一次 `wsl --shutdown` 再重新打开）即可全局生效。此后无论拔插多少次，`/dev/ttyUSB*` 都可直接读写，不再需要 `sudo`。

### 2.2 Windows 侧：首次共享两块 CH340G（仅未 Shared 时需要管理员权限）

仅当 `usbipd list` 显示设备为 `Not shared` 时，以**管理员身份**运行一次：

```powershell
powershell -ExecutionPolicy Bypass -File \\wsl.localhost\Ubuntu\home\xertion\Code\RoboEdge\tools\hardware\ch340g-wsl.ps1 -Action bind
```

共享状态由 `usbipd` 持久化保存，后续普通权限即可直接挂载。

---

## 3. 日常一键穿透脚本用法

脚本位置：`tools/hardware/ch340g-wsl.ps1`（同步到 Windows 工作区后亦可直接运行本地路径）。

```powershell
# 1. 查看 Windows 侧 CH340G 状态 + WSL2 侧 /dev/ttyUSB* 与 dialout 读写权限
powershell -ExecutionPolicy Bypass -File \\wsl.localhost\Ubuntu\home\xertion\Code\RoboEdge\tools\hardware\ch340g-wsl.ps1 -Action status

# 2. 一键将全部在线 CH340G 穿透至 WSL2 并自动校验节点权限
powershell -ExecutionPolicy Bypass -File \\wsl.localhost\Ubuntu\home\xertion\Code\RoboEdge\tools\hardware\ch340g-wsl.ps1 -Action attach

# 3. 卸载归还给 Windows（方便在 Windows 侧使用串口助手）
powershell -ExecutionPolicy Bypass -File \\wsl.localhost\Ubuntu\home\xertion\Code\RoboEdge\tools\hardware\ch340g-wsl.ps1 -Action detach

# 4. 热插拔故障实验模式：拔掉再插回原 USB 口自动重挂（按 Ctrl+C 结束）
powershell -ExecutionPolicy Bypass -File \\wsl.localhost\Ubuntu\home\xertion\Code\RoboEdge\tools\hardware\ch340g-wsl.ps1 -Action auto-attach
```

---

## 4. 物理接线与双向对账验收（M0 任务 6.3）

### 4.1 杜邦线接线（3.3V TTL 共地）

- 模块 A `TXD` ↔ 模块 B `RXD`
- 模块 A `RXD` ↔ 模块 B `TXD`
- 模块 A `GND` ↔ 模块 B `GND`
- **不要短接两块模块的 `VCC/5V/3.3V`**（两块板各自从 USB 取电，仅共地即可）。

### 4.2 双向逐字节对账命令（WSL2 终端执行）

**方向 A（`/dev/ttyUSB0` → `/dev/ttyUSB1`）**：

```bash
# 先启接收端
~/Code/RoboEdge/build/x86_64/roboedge-sim --mode serial-recv --serial-device /dev/ttyUSB1 --baud 115200 --count 50 --timeout-ms 10000
# 再启发送端（帧内含 52 00 03 0D 0A 11 13 FF 控制字符 + 32 位大端序号）
~/Code/RoboEdge/build/x86_64/roboedge-sim --mode serial-send --serial-device /dev/ttyUSB0 --baud 115200 --count 50 --interval-ms 10
```

**方向 B（`/dev/ttyUSB1` → `/dev/ttyUSB0`）**：对调 `--serial-device` 再跑一次。

**可选物理异常对照**：将接收端改为 `--baud 9600`，可复现波特率失配乱码（`mismatched_bytes > 0` 或接收超时）；发送中途拔掉 `TXD` 杜邦线不会触发 `EPOLLHUP`，而是触发接收超时。

---

## 5. 常见排障

| 现象 | 原因 | 解决方法 |
|---|---|---|
| `usbipd attach` 报设备忙 / 失败 | Windows 侧串口软件正占用 `COM5`/`COM6` 或 WSL2 未启动 | 关闭占用程序，先执行 `wsl -e true` 拉起 WSL2 再挂载 |
| `Permission denied` 打开 `/dev/ttyUSB0` | 当前 WSL 会话未刷新 `dialout` 附属组 | 执行 `id` 确认是否含 `dialout`；若已加组但当前会话未生效，重启终端或执行 `wsl --shutdown` |
| 两块 CH340G 顺序偶尔互换 | CH340G 无唯一 `iSerial`，内核按挂载到达先后顺序分配 `ttyUSB0`/`ttyUSB1` | 本工具双向对称验证不依赖固定编号；若在 M1+ 需要区分设备，可通过应用层握手/设备 ID 识别 |
| 拔掉发送端 USB 后，接收端未收 `Disconnected` | 物理 UART 对端掉电不会让本端串口芯片产生 `EPOLLHUP` | 符合硬件本质，在 M1b 中由 `timerfd` 看门狗触发 `DataHealth::STALE` |
