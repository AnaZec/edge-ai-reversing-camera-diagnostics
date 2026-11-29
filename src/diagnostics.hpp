#pragma once

#include <string>

enum class DiagnosticKind {
    ImageSourceFailure,
    InferenceFailure
};

struct DiagnosticEvent {
    DiagnosticKind kind;
    std::string message;
};

class DiagnosticSink {
public:
    virtual ~DiagnosticSink() = default;
    virtual void report(const DiagnosticEvent& event) = 0;
};