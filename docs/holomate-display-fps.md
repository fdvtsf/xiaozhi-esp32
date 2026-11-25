# HoloMate display FPS diagnostics

`CONFIG_DISPLAY_FPS_DIAGNOSTICS` defaults to off and is restricted to the
Waveshare HoloMate SPI board. All new state, calls, timer registration and SPI
callback replacement are behind this preprocessor guard, including the member
in `LcdDisplay`. Off means no added runtime code or object fields, not merely
suppressed logs. On adds measurement overhead, so it is not a production default.

Open PowerShell. Activate the existing HoloMate environment and build with FPS
diagnostics enabled (build only, no flash):

```powershell
Set-Location 'D:\xiaomiCloud\xiaozhi-1.3-holomate\xiaozhi-esp32'
$env:IDF_TOOLS_PATH = 'C:\Users\fh\.espressif'
. 'C:\esp\v6.0.2\esp-idf\export.ps1'
$env:XIAOZHI_IDF_TOOL_PATH = $env:PATH
python scripts/build_holomate_waveshare.py --display-fps
```

Build without `--display-fps` to turn it off:

```powershell
python scripts/build_holomate_waveshare.py
```

The Kconfig entry is in `main/Kconfig.projbuild`, under `Xiaozhi Assistant` ->
`HoloMate SPI display FPS diagnostics (runtime overhead when enabled)`.
Prefer the build helper above: its explicit on/off profile takes precedence over
manual menuconfig changes. Switching requires rebuilding and flashing the app;
there is no runtime toggle and disabling log verbosity is NOT equivalent.

The helper validates the generated
configuration; never edit generated sdkconfig manually. Audio diagnostics remain
off. Flash ONLY the app, not `idf.py flash` or `@flash_args`:

```powershell
python -m esptool --chip esp32s3 --port COM8 --baud 460800 --before default-reset --after hard-reset write-flash 0x20000 build-holomate-waveshare-idf6/xiaozhi.bin
```

## Reading the five-second summaries

- `gif`: frames decoded/rendered and submitted by `LvglGif::NextFrame` per second.
  Not necessarily frames actually presented; LVGL can coalesce submissions.
  Static PNGs yield zero GIF FPS, even if other UI areas refresh.
- `gif_work_avg/max`: time in GIF decode, canvas update and frame submission.
  It excludes subsequent LVGL drawing/transfer, and includes scheduler preemption;
  it is wall time, not CPU utilization.
- `refresh_done`: completed LVGL refresh batches per second, counted at the SPI
  DMA completion of the LAST strip only. It includes any UI refresh, not just GIFs,
  and is neither panel scan Hz nor guaranteed unique animation frames.
- `strips`: all SPI color-transfer completions, useful to distinguish batches from
  their 20-row chunks. Never treat this number as FPS.
- `gap_avg/max`: completed-event intervals ending in each reporting window. The
  previous timestamp survives reports so boundary-spanning stalls are not lost.
  The first-ever sample has no interval; intentional pauses/inactivity enlarge gaps.
- The window can exceed five seconds if LVGL is delayed; rates use measured time.

Each window with submitted GIF frames also emits one `DisplayGIF` summary:

- `source` identifies the in-memory GIF resource during this boot; `size` is its
  source canvas size before scaling. `mixed=1` means multiple resource addresses
  or sizes were submitted in this window. Stage averages then cover all those
  resources. Compare windows with the same source and `mixed=0`.
- `delay_min/max` is the minimum/maximum GIF-declared frame hold time, read after
  decoding the frame. It is a requested display duration, not decode work.
- `decode_avg/max` covers `gd_get_frame`, including disposal of the preceding
  frame and decoding of the next frame.
- `canvas_avg/max` covers the explicit `gd_render_frame` canvas update.
- `submit_avg/max` covers the frame callback (`lv_image_set_src` in the LCD path).
  Subsequent LVGL drawing and SPI transfer occur outside this interval.
- `due_late_avg/max` is how far the callback has passed the preceding frame's
  declared hold time when it starts advancing the GIF. Previous frame work,
  LVGL refresh, timer scheduling and preemption can all contribute. It is not
  isolated scheduler latency.

Stage durations are wall time, including preemption, not CPU utilization. They
are aggregated for submitted frames only. EOF and loop-delay paths that return
without submitting a frame are excluded. Small bookkeeping gaps between stages
remain part of `gif_work`. The diagnostic code does not change playback timing,
frame skipping, resource lifetime, task priorities or transfer configuration.

No per-frame printing, PCM capture, extra worker task, priority or SPI speed change.
Compare steady idle, listening and speaking windows with the SAME GIF resource.
Correlate with state logs and temperature. Do not infer a display bottleneck from
low FPS if the source GIF itself requests a low frame rate.

The SPI completion wrapper replaces esp_lvgl_port's callback only in diagnostic
builds and preserves its `lv_display_flush_ready()` call. No vendor code is edited.
# 关闭诊断构建 EAF4 + SPI DMA

微雪 HoloMate 的 `--dma-wait` 可以独立于 `--display-fps` 开启。不开 FPS 诊断时，DMA 完成回调只负责释放信号量并唤醒等待任务，不做计时、计数，也不创建诊断定时器。

激活 ESP-IDF 6.0.2 后，执行：

```powershell
python scripts/build_holomate_waveshare.py --build-dir build-holomate-waveshare-idf6-eaf --dma-wait --eaf-assets <素材目录>
```

素材目录需包含 `holomate_idle.eaf4` 和 `holomate_active.eaf4` 两份 240×240 RGB565 EAF4。建议使用 `esp_lv_eaf_player` 1.0.0 的转换工具（`--resize 240x240 --format rgb565 --codec lossless`），给两段素材分别设定所需帧周期。素材不随源码发布；不传素材目录则保留原 GIF 播放。上述命令不改变设备 AEC 默认设置；仅在复现之前的 AEC-off 对比时加 `--disable-device-aec`。
