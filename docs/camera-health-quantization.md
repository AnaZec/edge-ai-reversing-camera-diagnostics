# Camera-health model export and quantization

Issue #14 exports the [trained camera-health CNN](camera-health-cnn.md) to
float32 and INT8 TensorFlow Lite files. Both exports ran on the Ubuntu
development laptop. Float32 is the candidate for Raspberry Pi integration
because it preserved every Keras decision on the held-out test frames.

## Export and calibration

Both exports start from `build/camera-health-cnn/camera_health.keras`.
The float32 export preserves float input and output. The INT8 export uses
post-training quantization with `tf.lite.Optimize.DEFAULT` and restricts the
converter to `TFLITE_BUILTINS_INT8`. The converter reads all 200 preprocessed
Jungle training frames as representative inputs to estimate activation ranges.
The input and output tensor types are both `int8`.
[Post-training quantization](https://developers.google.com/edge/litert/conversion/tensorflow/quantization/post_training_quantization)

Images use the same grayscale, integer-floor nearest-neighbor resize to
160 × 80, and float32 normalization by 255 as in training. For INT8 inference,
the script encodes the normalized input and decodes the integer result with
the scales and zero points read from the model tensors.

| INT8 tensor | Scale as printed | Zero point |
|---|---:|---:|
| Input | `0.0039215689` | `-128` |
| Output | `0.00390625` | `-128` |

On the clear Make validation frame `make_00000.png`, Keras reported
`0.26523530`, float32 reported `0.26523528`, and INT8 returned `-42`.
Decoding `(-42 - (-128)) × 0.00390625` gives `0.33593750`. The decoded
INT8 score crosses the blockage cutoff while the Keras and float32 scores
stay below it.

## Track 1 comparison

All three versions ran on the same 200 Track 1 frames, with 100 clear and
100 blocked. The comparison applies `score > threshold` using the full
validation-selected cutoff from Issue #13, printed as `0.30285145`.
For INT8, it applies the cutoff to the decoded score. The comparison holds
the cutoff fixed so differences reflect the exported model scores.

| Model | File size | Accuracy | False alarms | Missed blockages | Decisions changed vs Keras | Max absolute score error vs Keras |
|---|---:|---:|---:|---:|---:|---:|
| Keras checkpoint | 46,009 B | 67.0% | 64 | 2 | 0 | 0 |
| TFLite float32 | 8,332 B | 67.0% | 64 | 2 | 0 | `2.08616e-07` |
| TFLite INT8 | 5,600 B | 50.0% | 100 | 0 | 38 | `0.0974034` |

INT8 saved 2,732 bytes (32.8%) relative to the float32 export. It predicted
blocked on all 200 frames at this cutoff. The 38 changed decisions flagged
36 additional clear frames and caught two additional blockages. Float32
retained the baseline's behavior, including its 64 false alarms. These
results compare file sizes and predictions on the development laptop at
the Issue #13 cutoff.

## Reproduce

From the repository root, use the Issue #13 virtual environment, prepared
dataset, checkpoint, and `threshold.json`.

```sh
build/camera-health-venv/bin/python scripts/export_camera_health_tflite.py &&
build/camera-health-venv/bin/python scripts/quantize_camera_health_tflite.py &&
build/camera-health-venv/bin/python scripts/compare_camera_health_exports.py
```

The export scripts exercise one Make frame and save
`camera_health_float32.tflite` and `camera_health_int8.tflite`. The comparison
checks the saved cutoff against the checkpoint and dataset fingerprints and
writes `tflite-comparison.json` with artifact hashes, sizes, score differences,
and confusion matrices. These outputs are under `build/camera-health-cnn/`.
