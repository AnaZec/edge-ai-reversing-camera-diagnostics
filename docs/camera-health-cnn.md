# Camera-health CNN

Issue #13 trains a small CNN to distinguish clear simulator frames from
frames with simulated blockages. This report records the Ubuntu run, the
baseline evaluation, and a second evaluation with a cutoff chosen on the
validation recording.

## Dataset and training

| Split | Recording | Clear | Blocked | Use |
|---|---|---:|---:|---|
| Train | Jungle | 100 | 100 | Fit the CNN weights |
| Validation | Make | 100 | 100 | Select the checkpoint and decision cutoff |
| Test | Udacity Track 1 | 100 | 100 | Evaluate the fixed checkpoint and cutoffs |

Each source frame and its simulated-blockage version stay within the same
split. The splits are grouped by recording. [Dataset preparation](camera-health-dataset.md)

| Property | Value |
|---|---|
| Input | 160 × 80 grayscale image, `float32` tensor of shape `(80, 160, 1)` per frame |
| Class labels | `clear = 0`, `blocked = 1` |
| Architecture | 8-filter convolution, max pooling, 16-filter convolution, global average pooling, one sigmoid output |
| Trainable parameters | 1,265 |
| Loss and optimizer | Binary cross-entropy, Adam with learning rate `0.001` |
| Training settings | Seed `42`, batch size `16`, up to `30` epochs, early-stopping patience `6` |
| Checkpoint selection | Lowest Make validation loss |
| Keras checkpoint | `build/camera-health-cnn/camera_health.keras`, 46,009 bytes in the recorded run |

The loader converts each image to grayscale and resizes it with integer-floor
nearest-neighbor sampling. Output pixel `(y, x)` reads source pixel
`(y * source_height // 80, x * source_width // 160)`. The loader converts the
pixel values to `float32` and divides them by 255. The output score is the
sigmoid value for the blocked class. A frame is blocked when its score is
strictly greater than the decision cutoff.

## Select the cutoff on Make

At the baseline cutoff of `0.5`, Make accuracy was 50.5%. The median score
was 0.252 for clear frames and 0.375 for blocked frames. Make ROC AUC was
0.996, indicating strong ranking even though most blocked scores fell below
the baseline cutoff.

The threshold selector kept the checkpoint fixed and chose a cutoff that
maximized balanced accuracy, the mean of clear recall and blocked recall.
Ties favored fewer missed blockages. The selected cutoff printed as
`0.302851`. The full value is stored in `threshold.json`.

| Cutoff on Make | Accuracy | Clear recall | Blocked recall | False alarms | Missed blockages |
|---|---:|---:|---:|---:|---:|
| `0.5` | 50.5% | 100% | 1% | 0 | 99 |
| Selected | 97.5% | 99% | 96% | 1 | 4 |

## Track 1 test results

The `0.5` baseline was evaluated first. The follow-up applied the cutoff
selected on Make to the same 200 Track 1 frames. Both evaluations used the
same checkpoint. The always-clear baseline labels every frame clear.

| Track 1 metric | Always clear | CNN at `0.5` | CNN at selected cutoff |
|---|---:|---:|---:|
| Accuracy | 50.0% | 53.0% | 67.0% |
| Clear recall | 100% | 100% | 36% |
| Blocked recall | 0% | 6% | 98% |
| False alarms | 0 | 0 | 64 |
| Missed blockages | 100 | 94 | 2 |

The selected cutoff produced the confusion matrix `[[36, 64], [2, 98]]`.
Rows are actual classes and columns are predicted classes, both ordered
`clear, blocked`. The lower cutoff caught 92 additional blockages and added
64 false alarms. The increase from one false alarm on Make to 64 on Track 1
shows the selected cutoff was sensitive to the recording. These results
measure performance on simulator frames with synthetic blockages.

## Reproduce the run

Prepare `build/camera-health` using the recording assignments above. Run the
following commands from the repository root on Ubuntu. Choose an unused
directory for `camera_run`.

```sh
python3 -m venv build/camera-health-venv &&
build/camera-health-venv/bin/python -m pip install \
  'tensorflow-cpu==2.21.0' 'Pillow==13.0.0' matplotlib
```

```sh
camera_python=build/camera-health-venv/bin/python
camera_data=build/camera-health
camera_run=build/camera-health-cnn-repro

"$camera_python" scripts/train_camera_health.py \
  --data "$camera_data" --out "$camera_run" --epochs 30 &&
"$camera_python" scripts/plot_camera_health_training.py \
  "$camera_run" --data "$camera_data" &&
"$camera_python" scripts/evaluate_camera_health.py \
  --data "$camera_data" --run "$camera_run" &&
"$camera_python" scripts/select_camera_health_threshold.py \
  --data "$camera_data" --run "$camera_run" &&
"$camera_python" scripts/evaluate_camera_health.py \
  --data "$camera_data" --run "$camera_run" --use-selected-threshold
```

The run directory contains `training.json` with the environment versions,
dataset manifest fingerprint, training history, and best epoch. `test.json`
records the baseline evaluation. `threshold.json` records the Make selection,
and `test-selected.json` records the Track 1 evaluation using that selection.
The evaluation reports include the checkpoint hash and confusion matrix.