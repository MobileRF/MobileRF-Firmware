# MobileRF 固件

[项目主页](https://github.com/MobileRF/MobileRF) · [硬件](https://github.com/MobileRF/MobileRF-Hardware) · [固件源码](https://github.com/MobileRF/MobileRF-Firmware) · [Android](https://github.com/MobileRF/MobileRF-Android) · [iOS](https://github.com/MobileRF/MobileRF-iOS)

ESP32-C3 SuperMini 与 CC1101，ESP-IDF 6.0.1。激活 ESP-IDF 环境后执行 `IDF_TARGET=esp32c3 idf.py build`。构建签名镜像需要本地签名私钥，详见 [OTA 与签名维护](OTA.md)。

## 独立构建

首次使用自己的密钥构建时，先激活 ESP-IDF 6.0.1。在仓库根目录执行以下命令。

```sh
test -f secure_boot_signing_key.pem || espsecure generate-signing-key --version 2 secure_boot_signing_key.pem
IDF_TARGET=esp32c3 idf.py build
espsecure verify-signature --version 2 --keyfile secure_boot_signing_key.pem build/mobilerf.bin
python3 tests/check_wave.py
```

仅在首次初始化空白开发板时使用 `idf.py -p PORT flash monitor`，将 PORT 换成实际串口。妥善保存你自己的私钥。官方 OTA 和自行签名的设备使用不同密钥，自建版本请关闭 App 的官方自动检查并使用自己签名的镜像。

## 多手机绑定与切换

- 0.3.0 固件名称采用 MobileRF 加蓝牙 MAC 后四位，例如 MobileRF-ABCD。手机按服务 UUID 搜索，Android 按完整地址区分板子，iOS 使用系统分配的外设标识。列表优先展示上次连接的设备，其余按蓝牙 RSSI 排序。扫描 18 秒后停止，点击「重新搜索」刷新。备注保存在本机，清空并保存即可恢复默认名。
- 初次点击「绑定并连接」，确认系统配对提示，短按对应板子的 BOOT。可通过 USB 串口核对板上输出的六位数字与手机一致。只在自己发起绑定时确认。绑定使用 BLE Secure Connections，控制命令和状态数据需要通过认证的加密连接。固件 0.4.3 起最多记住 5 台手机，同时只连接 1 台。先断开当前手机再切换。第 6 台绑定时自动移除最早绑定的手机，普通重连不改变顺序。被移除的手机再次绑定前，请先在系统蓝牙设置中忽略该设备。应用可记住多块板，每次只连接一块。
- 「我的设备」可查看已连接设备和信号强度。切换时先断开当前设备，再重新搜索。仅在需要清除全部绑定时，让板子通电且无连接，长按 BOOT 8 秒。板子清空所有绑定后重启，原手机还需在系统蓝牙设置中取消配对。此操作不会删除手机上的档案。

## 硬件和构建

| CC1101 | SuperMini |
|---|---|
|GND / VCC|GND / 3V3|
|GDO0 / GDO2|GPIO3 / GPIO10|
|CSn / SCK|GPIO7 / GPIO4|
|MOSI / MISO|GPIO6 / GPIO5|

模块使用 26 MHz 晶振。参考 [TI CC1101 数据手册](https://www.ti.com/lit/ds/symlink/cc1101.pdf) 的异步数据模式和 433 MHz PA 表。发射功率档位为 433 MHz 标称值，未经仪器校准。App 与固件 0.4.2 支持 −30、−20、−15、−10、0、+5、+7、+10 dBm。连接旧固件时仅前三档可用，在「我的设备 → 固件升级」可选择 App 内置的签名固件。断开后恢复 −30 dBm。灯控、特殊命令和档案回放共用功率档位。

## 数据

BLE 服务 0f13a000-5eee-483c-bf29-73436b9ac29d，特征 0f13a001-5eee-483c-bf29-73436b9ac29d，订阅通知后通过带响应写入控制。整数使用小端。协议版本 3 使用 V 发送射频设置、时序及首帧，U 更新当前帧并续期，拒绝旧版 T、L、C。R 传 kHz、配置编号和有符号门限。X 停止。S 回报模式、RSSI、错误、版本和累计溢出。D 为紧凑脉冲通知。

MobileRF-v2 录制头含完整协议快照、频率、实际解调配置和门限。t_ms 是手机收到数据块的相对时间。p 是 Base64，展开后依次为 P、16 位块序号、8 位有符号 RSSI、若干 16 位脉冲。最高位为电平，低 15 位为微秒数，超过 32767 微秒会截断。序号跳变可能是门限过滤、溢出或丢包。lost_edges 是硬件上报的累计溢出计数。已识别帧存为 MobileRF-frame。旧版 Lightstick-PWM81 和 MobileRF-v1 仍可打开。

GPL-2.0-or-later。灯控代码改编自 [PlutoDroid](https://github.com/RightFS/PlutoDroid)。

## 0.4.3 绑定回归

旧工程的 sdkconfig 会覆盖默认值。升级构建时检查 CONFIG_BT_NIMBLE_MAX_BONDS=5 和 CONFIG_BT_NIMBLE_MAX_CCCDS=16，保留单连接及 NVS 持久化。串口每秒显示 bonds=N/5，-1 表示读取失败。

1. 从已绑定 A 的 0.4.2 升级，确认自检成功、保留 A。依次绑定 B、C、D、E，每次都先断开前一台。
2. 重连 A 后断开并重启板子，确认仍有 5 条记录。在 F 上取消配对，确认仍可重连 A。
3. 确认 F 配对，检查数量仍为 5。重启后 B 至 F 应能直接连接，A 需要忽略设备并重新配对。再次加入 A 应淘汰 B。

## 0.5.0 接收频段

R 命令支持 300–348、387–464、779–928 MHz，步进 1 kHz。433 MHz 匹配网络和天线在其他频段可能明显失敏甚至收不到信号。V 命令仍限 387–464 MHz。用 `cc tests/bands.c -o /tmp/mrf-bands && /tmp/mrf-bands` 测试边界。

## 0.6.1 未知协议自动采集

已认证连接在待机时写入 A 01。S 状态 3 用 OOK 38.4 每隔 100 kHz 扫描三个接收频段，状态 4 按强度从高到低尝试 OOK 38.4、2-FSK、GFSK，每档最多 400 ms。手动 R 仍保留 OOK 9.6 和用户设定的记录门限。重新配置时清零近距离衰减。

候选峰最低 −92 dBm。锁定门限为峰值减 18 dB，最低 −92 dBm。解调时用 RSSI 加标称衰减估算输入强度。达到门限且有非零高、低电平时长即开始记录，未知协议无需固定内容、重复或帧间空隙。自动录制期间不再按门限清空缓冲，也不做脉宽去毛刺。时间量化、单个宽度最大 32767 微秒、缓冲容量和 BLE 吞吐仍有限制。

依据 [TI DN010](https://www.ti.com/lit/an/swra147b/swra147b.pdf) 使用 FIFOTHR.CLOSE_IN_RX。初始按扫描峰设置衰减，录制中按每 100 ms 的估计输入峰值更新。在 −39、−33、−27 dBm 依次升到 6、12、18 dB，低于相应切换点 5 dB 后回退，避免追随 OOK 低电平。上述窗口和阈值为项目初值，需结合实际板卡测量。

锁定时先通知 9 字节 L（字节 1–4 小端 kHz，5 配置，6 有符号锁定门限，7 有符号扫描 RSSI，8 初始衰减 dB），再进入接收状态 1。衰减切换时通知 J、衰减 dB、切换前的有符号 RSSI。旧版单字节 A 仍返回 8 字节 L，门限上限 −82 dBm，不发 J。客户端录制 20 秒，板端 24 秒兜底。未锁定返回待机错误 8，锁定通知失败为 9。X、BOOT 和断连均可中止。

在固件目录运行以下模拟测试。

```sh
for t in survey bands search_flow; do
  cc -std=c11 -Wall -Werror tests/$t.c -o /tmp/mrf-$t && /tmp/mrf-$t || exit 1
done
python3 tests/check_raw.py
python3 tests/check_wave.py
```
