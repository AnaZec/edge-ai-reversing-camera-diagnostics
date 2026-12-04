# Automotive camera-health diagnostic requirements

Issue #18 defines how the prototype reports rear camera image health during
reversing. The input is the vehicle's reverse selection, frame arrivals, and
the FP32 classifier's result or error. The output is one current operating
state and a set of active diagnostic fault flags. The model produces evidence
about image blockage. The diagnostic state reflects that evidence over time.
[Application interfaces](application-architecture.md) · [C++ inference](camera-health-cpp-inference.md)

## Prototype configuration

| Setting | Initial value | Purpose |
|---|---:|---|
| Blocked score cutoff | `0.30285145` | Use the cutoff recorded for the FP32 model. A score strictly above it is a blocked vote. |
| Blocked confirmation | 3 consecutive blocked votes | Require repeated evidence before reporting a blockage. |
| Clear confirmation and blockage recovery | 5 consecutive clear votes | Require sustained clear readings before reporting a clear view. |
| Frame deadline | 250 ms | Detect a missing first frame or a gap in frame arrivals. |
| Inference deadline | 50 ms | Bound the wait for a prediction after a request is issued. |
| Availability recovery | 3 consecutive successful predictions | Require a stable return of frames and inference before rechecking image health. |

The score cutoff comes from Issue #13. The counts and deadlines are initial
bench values. The 50 ms deadline gives room beyond the measured model-only
FP32 p95 of 2.27 ms for preprocessing and scheduling. Count-based decisions
are evaluated per valid prediction, so their time to confirm depends on the
rate of usable predictions. [Model evaluation](camera-health-cnn.md) · [Arm benchmark](camera-health-arm-benchmark.md) · [AUTOSAR diagnostic debouncing background, §7.7.3](https://www.autosar.org/fileadmin/standards/R24-11/CP/AUTOSAR_CP_SWS_DiagnosticEventManager.pdf#page=107)

## States and fault categories

| State | Meaning | Active flags |
|---|---|---|
| `Standby` | Reverse is disengaged. | None |
| `Checking` | Reverse is engaged and the monitor is collecting evidence for an initial or renewed classification. | None |
| `Clear` | The clear-vote streak met the confirmation count. | None |
| `Blocked` | The blocked-vote streak met the confirmation count. | `CameraBlocked` |
| `Unavailable` | An acquisition or inference failure has made the current image health unavailable. | One or more availability flags |

| Flag | Trigger |
|---|---|
| `CameraBlocked` | The monitor enters or remains in `Blocked`. |
| `FrameMissing` | The first-frame or inter-frame deadline expires. |
| `InferenceTimeout` | The inference request deadline expires. |
| `InferenceFailed` | An on-time request completes with `InferenceError` or an invalid score. |

The last three flags are availability faults. They can be active together.
A caller can use the state to distinguish an unconfirmed view from a confirmed
blockage and use the flags to distinguish acquisition failure from inference
failure.

## State transitions

```mermaid
stateDiagram-v2
    direction TB
    [*] --> Standby
    Standby --> Active: Reverse engaged
    Active --> Standby: Reverse disengaged
    state Active {
        [*] --> Checking
        Checking --> Clear: 5 clear votes
        Checking --> Blocked: 3 blocked votes
        Clear --> Blocked: 3 blocked votes
        Blocked --> Clear: 5 clear votes
        Checking --> Unavailable: Availability fault
        Clear --> Unavailable: Availability fault
        Blocked --> Unavailable: Availability fault
        Unavailable --> Checking: 3 successful predictions
    }
```

### Event and timing rules

- The monitor receives a monotonic time on each update. A reverse session
  begins at engagement. A fresh frame belongs to that session and has a
  sequence number greater than the last accepted one. Frame arrival is
  measured at the acquisition boundary, using the monitor clock. Recorded
  video timestamps remain media timestamps.
- The first-frame deadline starts at reverse engagement. Each fresh frame
  arrival re-arms the deadline. Each deadline can expire once, and a later
  fresh arrival starts a new deadline.
- A single inference request can be outstanding. It has a unique request ID
  tied to a fresh frame in the active session. Issue at most one request for
  each frame. Its deadline starts when the frame is submitted for inference,
  including preprocessing. Newer frame arrivals re-arm the frame deadline
  while the pending inference keeps its own deadline. The adapter serializes
  access to the interpreter and starts another request when the worker is
  available, even when the monitor has already expired the previous request.
- A completion is eligible when it matches the outstanding request in the
  current session and arrives strictly before its deadline. Accept it once.
  Duplicate, expired, or foreign-session events leave the state and counters
  untouched. A valid prediction contains a finite score in `[0, 1]`.
- Process reverse changes first. If reverse is engaged, evaluate all existing
  deadlines due at that timestamp before processing new frame and completion
  events. A deadline is due at equality. Evaluate all simultaneous expiries
  before invalidating pending requests, so all due fault flags are captured.
  The monitor advances deadlines at diagnostic updates even when inference
  has supplied no completion.
- An availability fault immediately enters `Unavailable`, adds its flag to
  the active set, discards pending work, and resets classification and
  recovery counts. While unavailable, continue accepting fresh frames and
  eligible inference requests. Count only successful predictions on frames
  accepted after the most recent fault in event order. Three successes in a
  row clear all availability flags and enter `Checking`. Classification votes
  start with the next prediction.

## Requirements and planned tests

Run the planned tests with a controllable monotonic clock, a fake frame
source, and a fake inference adapter. Inject timestamps and scores directly
to exercise the edge cases deterministically. Each test observes the state,
fault flags, and issued requests as applicable.

| Requirement | Required behavior | Planned test |
|---|---|---|
| `CH-01` | Start in `Standby`. While reverse is disengaged, suppress health inference requests and all active flags. | `T-01` Start with reverse off. Send a frame and a completion, and advance past both deadlines. Expect `Standby`, no flags, and zero requests. |
| `CH-02` | Enter `Checking` on reverse engagement and start the first-frame deadline. | `T-02` Engage at `t=0` with no frame. Expect `Checking` and no flags at `t=249 ms`. |
| `CH-03` | Reverse disengagement immediately enters `Standby`, clears flags and counts, and invalidates the session's pending request and deadlines. | `T-03` Disengage from `Blocked` and from `Unavailable`. Also disengage at a pending request's deadline. Expect `Standby` with no flags in all cases. Re-engage and deliver an old completion. Expect `Checking` with no vote from it. |
| `CH-04` | Accept only fresh frames and a matching, current, timely completion. Use each frame and result at most once. | `T-04` Inject an equal sequence, a lower sequence, a second request for an accepted frame, and a duplicate completion. Check that only a newer frame updates the frame deadline and only one completion contributes a vote. |
| `CH-05` | Vote blocked for a valid score strictly above the configured cutoff, and clear for a valid score at or below it. | `T-05` Feed a score just below the cutoff, equal to it, and just above it. Expect clear, clear, and blocked votes respectively. |
| `CH-06` | Confirm `Clear` from `Checking` after five consecutive clear votes. | `T-06` Feed four clear votes and expect `Checking`. Feed a fifth and expect `Clear` with no flags. |
| `CH-07` | Confirm `Blocked` from `Checking` or `Clear` after three consecutive blocked votes. A vote for the other class resets the streak. | `T-07` In both starting states, feed blocked, blocked, clear, blocked, blocked, blocked. Expect `CameraBlocked` only at the final vote. |
| `CH-08` | Retain `Blocked` and `CameraBlocked` until five consecutive clear votes recover the view or a state change suspends the classification. | `T-08` In `Blocked`, feed four clear votes, then a blocked vote to reset recovery. Feed five more clear votes. Expect the flag through the fourth new clear vote and `Clear` on the fifth. |
| `CH-09` | Set `FrameMissing` at 250 ms without a fresh frame, measured from engagement or the last fresh frame. | `T-09` Test the first-frame deadline at `249` and `250 ms`. Repeat after a frame at `200 ms`. Expect the new expiry at `450 ms`. A frame arriving exactly at that time is processed after expiry. |
| `CH-10` | Set `InferenceTimeout` when a request reaches 50 ms without an eligible completion. Expire the request even if the worker never returns. | `T-10` Start at `100 ms`. In separate runs, complete at `149 ms`, complete at `150 ms`, and omit the completion. Expect acceptance only at `149 ms` and a timeout at `150 ms` in the other runs. Check that a result arriving later is ignored. |
| `CH-11` | Set `InferenceFailed` on an eligible `InferenceError` or invalid score. | `T-11` Inject a backend error, NaN, infinity, and a score outside `[0, 1]` in separate on-time requests. Expect `InferenceFailed` and `Unavailable` for each. |
| `CH-12` | Prioritize `Unavailable` over the camera classification when any availability fault is active. Record every availability flag that is raised. | `T-12` From `Blocked`, schedule a pending request and a frame deadline to expire together. Expect `Unavailable` with `FrameMissing` and `InferenceTimeout`. |
| `CH-13` | Reset availability recovery on each new availability fault. After three consecutive eligible successes on fresh post-fault frames, clear the availability flags and enter `Checking`. | `T-13` Raise a fault and feed two successes, then a second fault. Feed three successful predictions on newer frames. Expect `Unavailable` until the third. On the following prediction, expect the first classification vote of the new streak. |
