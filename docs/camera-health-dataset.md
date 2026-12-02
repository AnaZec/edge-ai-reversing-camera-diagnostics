# Camera-health dataset

The input is one forward-facing grayscale frame. The two classes describe
whether the central road view is usable in the selected source images.

| Label | Criteria |
|---|---|
| `clear` | A source frame whose central road view is visible and unobstructed. |
| `blocked` | A copy with a simulated opaque, textured obstruction covering at least half of the central region. The central region is the middle half of the frame's width and height. |

Review original recordings for obvious obstructions, ambiguous visibility and
corrupt frames when choosing material. The script assumes selected originals are
clear. The blocked examples represent simulated obstructions.

## Source format

Each input directory contains `driving_log.csv` and `IMG/`. The script reads
the center-camera filenames from the first CSV column. It supports headerless
logs and Windows paths by looking up each filename under the local `IMG/`.
Pictures are stored as grayscale PNG without resizing. The steering labels are
unused for this classification task.

## Assign whole recordings

Make a CSV with columns `split,recording_id,drive_dir,source`. Use one row per
independent recording directory. Fill in the actual folder path and original
download URL or other provenance. Each of `train`, `val` and `test` needs a
recording. Keep clips, camera views and derivatives from the same underlying
drive together in one split. A large number of images from a single drive is
still one source group.

The script checks for repeated recording IDs and resolved directories. It also
checks exact original grayscale pixel hashes across splits for the sampled
images. Review the recording history when assigning groups, since adjacent
frames or edited copies of one drive can have different hashes.

## Verified dataset

| Split | Recording | Clear | Blocked |
|---|---|---:|---:|
| Train | Jungle, April 10, 2022, 12:44–12:48 | 100 | 100 |
| Validation | Make, April 10, 2022, 12:24–12:29 | 100 | 100 |
| Test | Udacity Track 1 sample | 100 | 100 |
| Total | Three source recordings | 300 | 300 |

The Jungle and Make recordings came from the same Kaggle release. Their CSV
files contain 3,404 and 3,930 rows respectively. The test recording came from
Udacity's sample archive and is held out by recording. The generation run used
100 originals per recording and the default seed of 42.
[Kaggle release](https://www.kaggle.com/datasets/andy8744/udacity-self-driving-car-behavioural-cloning) · [Udacity sample archive](https://d17h27t6h515a5.cloudfront.net/topher/2016/December/584f6edd_data/data.zip)

## Run

Install Pillow in a Python virtual environment. Preview one recording:

```sh
python scripts/prepare_camera_health.py \
  --preview /path/to/recording --out build/camera-health-preview.png
```

Build the dataset once the recording CSV is populated. Use each split and
recording from the table above and set `drive_dir` to its extracted folder.
The `source` field takes the download URL.

```sh
python scripts/prepare_camera_health.py \
  --recordings /path/to/recordings.csv --out build/camera-health \
  --per-recording 100 --seed 42
```

The output has `train/`, `val/` and `test/`. Each contains a `clear/` and
`blocked/` folder. `recordings.csv` records the input recording assignments.
`manifest.csv` lists the individual output files, source frames, hashes, labels
and synthetic-mask metadata. The preview shows four original and generated
pairs for visual review.

Keep the final test split held out during training and model selection.
Performance on it measures detection of simulated obstruction on held-out
recordings. Evaluation with actual lens obstruction requires actual captures.
