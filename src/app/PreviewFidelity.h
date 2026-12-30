#pragma once

#include "core/Types.h"

#include <QString>
#include <algorithm>

namespace pencil {

enum class PreviewFidelity {
    Draft,
    Default,
};

constexpr int kDraftFidelityWorkingSize = 900;

inline QString previewFidelityName(PreviewFidelity fidelity)
{
    return fidelity == PreviewFidelity::Draft ? QStringLiteral("draft") : QStringLiteral("default");
}

inline PreviewFidelity previewFidelityFromName(const QString &name,
                                               PreviewFidelity fallback = PreviewFidelity::Default)
{
    if (name == QLatin1String("draft"))
        return PreviewFidelity::Draft;
    if (name == QLatin1String("default"))
        return PreviewFidelity::Default;
    return fallback;
}

inline AlgorithmSettings applyPreviewFidelity(AlgorithmSettings algorithm, PreviewFidelity fidelity)
{
    if (fidelity == PreviewFidelity::Draft)
        algorithm.workingSize = std::min(algorithm.workingSize, kDraftFidelityWorkingSize);
    return algorithm;
}

} // namespace pencil
