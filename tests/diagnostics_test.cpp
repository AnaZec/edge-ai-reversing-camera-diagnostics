#include "diagnostics.hpp"

#include <vector>

class RecordingSink : public DiagnosticSink {
public:
    void report(const DiagnosticEvent& event) override {
        events.push_back(event);
    }

    std::vector<DiagnosticEvent> events;
};

int main() {
    RecordingSink recording;
    DiagnosticSink& sink = recording;

    sink.report(DiagnosticEvent{
        DiagnosticKind::ImageSourceFailure,
        "could not read frame"
    });

    if (recording.events.size() != 1) {
        return 1;
    }

    const auto& saved = recording.events.front();
    if (saved.kind != DiagnosticKind::ImageSourceFailure ||
        saved.message != "could not read frame") {
        return 1;
    }

    return 0;
}