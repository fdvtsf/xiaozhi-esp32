# HoloMate 双模式语音交互

## 范围与当前状态

适用于 Waveshare HoloMate 双麦分支。`CONFIG_HOLOMATE_DUAL_CONVERSATION_MODE=y`
由构建脚本本地配置保证；其他板卡不默认启用。默认 WAKE_ONLY。

设备端实现不等于服务端端到端验收完成。本仓库没有部署服务端代码，也没有
服务端 realtime ASR 能力协商字段，所以工具明确返回
`server_capability_verified=false`。如果服务器播放期间不处理实时上行音频、
不返回 STT，或不执行 abort，不能实现自然插话，不能仅靠客户端补齐。

## 当前链路与修改

ES7210 四槽 TDM：slot0 Mic1 / slot1 ES8311 DAC 回采 / slot2 Mic2 / slot3 未用。
BoxAudioCodec 提取重排 `[0,2,1]` → 24 kHz 三通道 → 同步重采样 16 kHz MMR
→ AFE FD（AEC + 双麦 SE/BSS、既有 AGC/VAD）→ 单声道。
AFE 单声道同时服务 WakeNet 或 MultiNet；开启收音上传时另送 Opus → MQTT/UDP 或 WebSocket。
播放路径为服务端 Opus → 解码 → PCM → ES8311 → NS4150B，DAC 回采通过 ES7210
第三路与双麦同帧同步采集。未更改 GPIO、槽位、模拟增益、NS/AGC 参数、模型和协议格式。

- WAKE_ONLY：播放时关闭普通语音输出/上行，保留唤醒检测；非唤醒 STT 不触发打断。
- NATURAL：使用现有 `listen mode=realtime`，播放时继续上传 AFE 音频。
  当前播报期间观察到 AFE VAD 语音起点，加上有效非空最终 STT，才触发本地清空旧
  解码/播放队列并发送 abort，然后进入 Listening。每次新播报/模式切换清除旧 VAD 证据。
  VAD 事件本身只更新既有状态，不触发 abort。`final=false` 的部分结果不打断。
- 模式通过 NVS `conversation/mode` 持久化；写入失败返回错误，不重启。
- 模式切换在主任务执行，不关闭音频会话；保持当前 TTS、采集重采样器与 BSS 会话。
- AEC 与 SE 独立：SE 始终初始化且不调用 disable；两种模式均固定开启 AEC，
  包括待唤醒和播放间隙，不再按播放状态切换。初始化启动 AFE 任务前开启 AEC，
  后续线程内控制仍保持开启。已删除播放通知、尾窗计时和逐帧 AEC 重检查。
  模式只决定收音上传与打断权限，不改变 AEC/BSS，不重建 AFE。
- MultiNet Start/Stop 同样在 AFE 线程执行，避免主线程与推理并发变更状态。

## 语音切换

在线且唤醒后说「开启自然对话」或「关闭自然对话」。服务端 LLM 需要实际调用 MCP：

```json
{"name":"self.audio.set_conversation_mode","arguments":{"mode":"NATURAL"}}
```

关闭时 `mode=WAKE_ONLY`。工具描述也包含「开启实时对话」「允许打断小智」
「关闭连续对话」等表达。意图到工具调用由服务端 LLM 完成，不是固件内置离线中文
意图分类器。普通模式正在播放时，先说唤醒词再发切换指令。

## 可执行测试

主机回归：`python -m unittest discover -s scripts/tests -q`。
新增 `test_conversation_mode.py` 验证配置、持久化、无重启/断连和 MMR/BSS 接入；
`conversation_policy_test.cc` 实际运行 9 项策略断言，包括最终 STT/空文本、模式、
固定 AEC 与既有可控 AEC 策略。可用 `CXX` 指定主机 C++ 编译器，缺失时会明确跳过。

构建：使用已有 `Build-Flash-HoloMate-Waveshare.ps1`，不要为了测试打开 PCM dump。
日常测试烧录仅使用 app-flash，保留 assets/NVS，不能全片擦除。

## 真机验收（必须执行，编译不能代替）

1. 清除 conversation/mode 或全新 NVS 时启动，日志应为 WAKE_ONLY。
2. 普通模式要求连续播报 30 秒，直接说话、拍手和播放背景音乐各 10 次，旧 TTS
   不应取消；唤醒词应停止旧播报并接收新指令。
3. 唤醒后开启自然对话，查看工具返回 NATURAL/persisted=true。
   播放长回复时不说唤醒词直接插话，必须同时看到 realtime 上行、最终 STT、
   `Natural interruption confirmed by server ASR`、abort 和新回复。
4. 若看不到 STT：核查服务端是否播放时仍解码实时音频并执行 VAD/ASR；
   若 STT 有但新指令丢失：核查 abort 是否仅取消旧 TTS、是否误取消新一轮请求。
   当前协议没有 turn/response ID；服务端必须顺序处理取消和新回复，迟到的旧 TTS
   start 在客户端无法可靠区别。不要声称客户端能完全解决这种协议歧义。
5. 切换模式期间保持已有会话与播放；重启后检查模式保持。测试至少 20 次往返切换，
   同时测试网络断线恢复、按钮停止和唤醒词打断。
6. 两种模式都检查启动日志 MMR/3 channels/se_init=1，以及
   `AEC policy=FIXED_ON; runtime=1; SE unchanged`。待机、停播和模式切换均不应
   出现 AEC runtime=0。检查首句是否丢字、误唤醒/误打断是否改善。
7. 双麦分别遮挡或定向说话验证信号；必要时用既有条件编译 dump 检查各节点，但
   dump 会增加负载，不能拿有 dump 的破音当生产固件验收结果。

## 限制与风险

自然模式确认打断的延迟取决于服务端最终 ASR 返回，并非本地检测到首个音节就停止。
客户端清空队列不能撤回已写入 I2S/DAC 的 PCM，因此还可能有一个短尾声。
本次只移除动态 AEC；未同时修改 VAD 边沿证据或实际播放状态判断，便于单变量对比。
此前观察到编码丢帧及 MQTT 重连，固定 AEC 是否改善这些问题必须重新真机验证。
AEC 不能保证背景人声、残余回声永远不产生有效 STT，误触发率仍需要实测。
上述服务端配合、听感、误唤醒/误打断和长时间线程稳定性未经过主机测试验证。

## 本次验证记录

修改/新增文件：

| 文件 | 内容 |
| --- | --- |
| `main/application.cc` / `main/application.h` | 模式持久化、上传门控、VAD+ASR 确认、取消旧播放 |
| `main/audio/conversation_policy.h` | 可主机测试的模式/文本/固定 AEC 策略 |
| `main/audio/audio_service.cc` / `main/audio/audio_service.h` | 不中断 TTS 的收音切换、原子 VAD 状态；删除播放 AEC 通知 |
| `main/audio/engines/afe_audio_engine.cc` / `main/audio/engines/afe_audio_engine.h` | 保持双麦 SE，固定 AEC、线程内控制 |
| `main/boards/waveshare/holomate-waveshare-s3-lcd-1.3/holomate_waveshare_board.cc` | 本地 MCP 工具注册 |
| `main/Kconfig.projbuild` | HoloMate 双模式开关 |
| `scripts/build_holomate_waveshare.py` | 本地构建配置开启并验证功能宏 |
| `scripts/tests/test_conversation_mode.py` / `scripts/tests/conversation_policy_test.cc` | 回归与可执行策略测试 |
| `docs/holomate-conversation-modes.md` | 架构、使用方式、验收步骤和限制 |

- ESP-IDF 6.0.2、ESP-SR 2.5.5、Waveshare HoloMate 分支编译成功。
- 生产配置双模式宏开启，音频诊断宏关闭；MQTT 与 WebSocket 客户端均参与编译。
- 上一版主机回归 150 项：149 通过、1 跳过（无系统主机 c++ 的 ESP-VoCat 测试）。
  新增策略 C++ 测试通过隔离的 Zig 主机编译器实际运行，不是仅做源码检查。
- 固定 AEC 版本编译成功，应用 3,002,496 字节，分区余量 27%。回归 151 项：
  149 通过、1 跳过、1 因 Windows 应用控制策略 WinError 4551 阻止运行
  （既有 Ogg 主机测试）。新增固定 AEC 策略和 C++ 断言通过，未绕过系统策略。
- 此固定 AEC 版本未烧录、未更新设备 assets、未提交或推送；设备目前仍为之前
  已烧录的动态 AEC 版本。真机验收项与部署服务端兼容性待验证。
