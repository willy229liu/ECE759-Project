# Presentation 素材

投影片本身在 Google Slides（大家一起編輯），這個資料夾只放圖和數字。

資料來源（都在 `results/`）：

- `results/exp-135477/summary.csv`：Slurm job 135477，主要數據。密度格已經 cache 在 GPU 上（commit `9832c3b`），也包含 8-bit 密度（commit `b78c0ac`）。
- `results/exp-128810/summary.csv`：Slurm job 128810，舊版（每個 frame 都重新上傳密度格）。只用在圖 4 的「Before」那一條。

重新產生圖（需要 matplotlib）：

```bash
python3 scripts/make_presentation_figures.py results/exp-135477 results/exp-128810 presentation
```

## 測試環境

- Euler，AMD EPYC 9254，Slurm 分到 16 個 CPU = 8 個實體核心（每核 2 個硬體執行緒）
- GPU：NVIDIA RTX 4000 Ada，CUDA 13.0
- 場景：`layered`，`angled` 相機；標準工作量 = 720 x 720、256³ 密度格、step 0.0125
- 時間都是中位數

## 重點數字（job 135477，標準工作量）

| 版本 | 時間 / frame | 相對 serial |
|---|---|---|
| Serial CPU | 1968 ms | 1x |
| OpenMP 8 threads | 247 ms | 8.0x |
| OpenMP 16 threads | 188 ms | 10.5x |
| CUDA 完整呼叫（密度格留在 GPU） | 2.4 ms | 814x |
| CUDA 只算 kernel（16x8 block） | 2.11 ms | 933x |

CUDA 每個 frame 的時間（16x16 block，global memory）：

| | 上傳 | kernel | 下載 | 合計 |
|---|---|---|---|---|
| 舊版：float，每 frame 上傳 | 2.59 ms | 2.07 ms | 0.28 ms | 4.93 ms |
| 新版：float，留在 GPU | ≈ 0 | 2.12 ms | 0.28 ms | 2.40 ms |
| 新版：8-bit，留在 GPU | ≈ 0 | 2.30 ms | 0.28 ms | 2.58 ms |

第一次上傳（只做一次）：float 2.66 ms，8-bit 0.71 ms。8-bit 另外要在 CPU 上轉換一次，約 25 ms。

正確性（和 serial 的 PFM 圖比較）：

| 版本 | RMSE | 最大誤差 |
|---|---|---|
| OpenMP（所有 thread 數） | 0 | 0（完全相同） |
| CUDA，FMA 開 | 5.2e-8 | 6.3e-7 |
| CUDA，FMA 關（`--fmad=false`） | 1.8e-9 | 1.5e-7 |
| CUDA，8-bit 密度 | 4.9e-5 | 5.6e-4 |

所有誤差都小於 8-bit 輸出的一階 1/255 ≈ 0.004，肉眼看不出差別。

## Viewer FPS（筆電，錄屏模式，720 x 720）

這組是 Demo 影片用的，在 Willy 的筆電上量，**不是 Euler**，不要和上面的加速比混在一起比。

- 資料：`results/viewer-fps-laptop/`（`summary.csv` 和每個 backend 的原始 `--stats` JSON）
- 重新量：`python scripts/measure_viewer_fps.py build-app-openmp-cuda/fog_viewer.exe results/viewer-fps-laptop`
- 環境：Intel Core Ultra 9 275HX（24 執行緒）、RTX 5080 Laptop GPU、CUDA 13.5、Windows 11，插電，240 Hz 螢幕，vsync 開
- 設定：`--record`，標準工作量（720 x 720、256³、step 0.0125），去掉前面的暖機 frame 後取中位數

| Backend | Render | 非渲染（上傳、UI、顯示） | 一個 frame | 畫面上的 FPS |
|---|---|---|---|---|
| CUDA | 1.54 ms（含拷回 CPU 2.19 ms） | 1.32 ms | 3.51 ms | 240（被 240 Hz 螢幕限制，GPU 本身約 285） |
| OpenMP 24 threads | 94.2 ms | 1.18 ms | 95.4 ms | 10.5 |
| Serial CPU | 1241 ms | 0.85 ms | 1241 ms | 0.81 |

- 顏色轉換改在 GPU 上做之後（commit `dc8daea`），非渲染時間每個 frame 只剩約 1 ms；之前 CPU 轉換每個 frame 要約 17 ms，CUDA 只能跑到約 50 FPS。
- `--stats` 每個 frame 會多算一次 image hash，所以 `summary.csv` 裡的 `fps_stats_run` 比較低（CUDA 207）；`fps_without_hash` 比較接近錄影時畫面上的數字。

## 圖

1. `1_openmp_scaling.png`：1→8 threads 接近線性（7.97x），16 threads 用到 hyper-threading 只有 10.5x
2. `2_backend_comparison.png`：三個 backend 在同一個工作量下的時間（log scale）
3. `3_cuda_block_size.png`：16x8 global 最快（2.11 ms），32x32 慢約 20%；texture 比 global 慢 11–15%（32x32 差不多）
4. `4_cuda_time_breakdown.png`：舊版 vs 新版 vs 8-bit 每個 frame 的時間
5. `5_problem_size.png`：時間 ≈ pixel 數 × 每條光線的取樣數；加速比在各工作量下都很穩定

`render_720.png`、`render_1440.png` 是渲染結果。

## 注意（報告時要誠實說的地方）

- **雜訊大小**：同一個設定在不同實驗裡會差約 4%，所以 4% 以內的差別（例如 FMA 開/關的速度）不能說是真的差異。
- **8-bit 沒有變快**：資料量變成 1/4，但 kernel 沒有變快（global 反而慢約 9%，因為每次讀取都要轉回 float）。這表示瓶頸大概不是記憶體頻寬，而是取樣的計算。要確認需要 Nsight Compute（列為 future work）。
- CUDA 的加速比是拿 kernel 時間和 serial 比；serial 本身沒有資料搬移，所以「kernel only」對 serial 比較公平，「完整呼叫」代表實際使用時的速度。
