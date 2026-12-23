# Origin and changes

## Engine: `engine/`

From [lspr98/conformer-stt-s3](https://github.com/lspr98/conformer-stt-s3), commit `a714e4737d92f395e674d77728b082a8579e6de6`, Copyright 2026 lspr98, Apache License 2.0 ([LICENSE](LICENSE)). Changed files say so in their first lines. The assembly kernels are unchanged.

| Change | Why |
|---|---|
| Right-hand operands go to internal SRAM in tiles (`tlib_tile`) instead of whole | 32-64 KB of SRAM instead of 256 KB |
| The input of the second 2D convolution is unfolded tile by tile | it alone needed 253 KB for each audio chunk |
| Attention computes only the elements that survive the relative shift, and combines scores in place | half the work of that product, less PSRAM |
| Both cores take rows on demand (`tlib_parallel`), also for softmax and the depthwise convolution | replaces upstream's co-worker task; upstream did not wait for the second core after dequantizing products |
| Audio windows overlap by 352 samples | upstream loses 3 of 36 spectrogram frames at every chunk border |
| Own FFT | removes the esp-dsp dependency, same code on host and device |
| Shapes in fixed arrays, no `std::vector`, `std::list`, `std::string`, `std::print` | no `malloc` and no abort while the model runs, builds with ESP-IDF 5.5 |
| Tensors come from `src/stt_model.cpp`: mapped partition or streamed file | replaces `tlib_flash.cpp` and `flash_callback` |
| Microphone, LED, recording and inference tasks left out | the app does its own recording |

Everything outside `engine/` was written for LumiOS.

## Model: `model.bin` (not in git)

By lspr98, a distilled and quantized version of [nvidia/stt_en_conformer_ctc_small](https://huggingface.co/nvidia/stt_en_conformer_ctc_small) by NVIDIA, [CC-BY-4.0](MODEL_LICENSE.cc-by-4.0.md). The changes to NVIDIA's model are listed in [MODEL_README.md](MODEL_README.md). LumiOS uses the file unmodified. A product that ships it has to keep this attribution. Neither author endorses LumiOS.
