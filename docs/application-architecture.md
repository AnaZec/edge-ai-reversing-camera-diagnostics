# Application architecture

The application will ask an image source for a frame, pass the frame to
inference, and report failures through a diagnostic sink.

```mermaid
flowchart LR
    S["Image source"] -->|"Owned frame or status"| A["Application"]
    A -->|"Borrowed frame"| I["Inference"]
    I -->|"Prediction or error"| A
    A -->|"Failure event"| D["Diagnostic sink"]
```

## Module boundaries

| Interface | Responsibility | Independent test |
|---|---|---|
| `ImageSource::next()` | Return a frame, end of input, or a read error. | A fake source returns one frame and then `EndOfInput`. |
| `Inference::predict()` | Read a frame and return a prediction or an inference error. | A fake predictor returns a fixed score for a sample frame and an error for an empty frame. |
| `DiagnosticSink::report()` | Accept an event with a failure kind and a human-readable message. | A recording sink saves the event so the test can check both fields. |

## Frame ownership and lifetime

A `Frame` owns its pixel bytes in a `std::vector<std::uint8_t>`.
The current format is tightly packed grayscale, with one byte per pixel
in row order. A usable frame has `width × height` bytes.

The source returns its result by value. The caller can keep that result
while requesting another frame. Inference borrows the frame through
`const Frame&` for the duration of `predict()`. It must finish reading
the frame before the call returns. A diagnostic sink that keeps an event
beyond `report()` copies it into its own storage.

## Error handling

`EndOfInput` is a normal result for a finite source. The application can
finish processing without reporting a failure. `ImageSourceError` and
`InferenceError` carry error messages. The application can map them to
`ImageSourceFailure` and `InferenceFailure` diagnostic events.

A successful prediction carries a `blocked_score` from `0.0` to `1.0`.
Higher scores indicate more evidence of obstruction. A score of zero
is a valid prediction.

## Platform boundary

The interface headers use standard C++17. Linux camera access, model
runtime calls, and log output belong in implementations behind those
interfaces. Test implementations can run on Ubuntu without a camera,
model runtime, or Raspberry Pi.

The diagram shows the intended application flow. The current tests
exercise the contracts independently.

## Verify on Ubuntu

```sh
cmake --build build &&
ctest --test-dir build --output-on-failure
```