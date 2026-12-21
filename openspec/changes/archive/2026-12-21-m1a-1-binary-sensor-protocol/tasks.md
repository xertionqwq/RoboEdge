# M1a-1 实施任务

- [x] 1. 在 `roboedge_core` 中实现 `byte_codec.hpp`、`crc16.{hpp,cpp}` 与 `binary_sensor_protocol.{hpp,cpp}`，并接入 `CMakeLists.txt`（保持零第三方依赖与零编译告警）。
- [x] 2. 在 `tests/unit/` 新增 `binary_sensor_protocol_test.cpp`，完整覆盖大小端、CRC 标准向量、UDP 严格单帧解码、单字节分片/粘包/超大块续喂、坏 CRC、`AA AA 55` 伪帧头、PayloadLen 篡改增大（含救回 F2 与静默 `reset()`）等全部 Scenario。
- [x] 3. 运行 `x86_64`、`ARM64 QEMU` 及 `ASan + UBSan` 全套构建与 `ctest` 回归验证，完成 Code Review 与中文契约注释复核。
