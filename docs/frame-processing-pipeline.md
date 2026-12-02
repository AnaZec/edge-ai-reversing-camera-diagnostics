# Frame-processing pipeline

An acquisition thread calls `ImageSource::next()` and moves each frame into
a bounded queue. The calling thread takes frames from the queue and processes
them outside the queue lock.

## Ownership and overload

The queue owns the frames waiting for processing. When the processing thread
takes a frame, its pixel vector moves out of the queue. The processing
function borrows that frame for the duration of the call.

A full queue discards the oldest waiting frame before it accepts a newer
one. For example, with a capacity of two, adding frames 1, 2 and 3 leaves
frames 2 and 3 and increments the drop counter once. Acquisition and
processing can each hold one additional frame outside the queue.

A mutex protects the queue and counters. A condition variable allows the
processor to sleep while the queue is empty. End of input or an acquisition
error closes the queue, wakes the processor, and lets it drain the remaining
frames. Any acquisition error is reported to the caller.

## Metrics

`peak_depth` is the largest number of waiting frames. `dropped` counts
frames discarded on overflow. `processed` counts frames that completed
processing. `final_depth` reports how many frames are left when the run ends.

`processing_mean_us` and `processing_max_us` time the processing function
with a steady clock. The measurement covers the work in that function,
including the demo's simulated delay. Queue wait time is separate.

## Verification

`frame_pipeline_test` checks the drop policy with capacity two. It verifies
that frames 2 and 3 are returned in order, tests frame ownership across the
handoff, and checks that the pipeline drains on end of input or source error.

Run `frame_pipeline_demo WIDTH HEIGHT FPS FILE CAPACITY PROCESS_MS` with a
raw grayscale recording. The source reads at file speed, and FPS sets
the frame timestamps. A small capacity and a processing delay make
overload visible in the reported counts.