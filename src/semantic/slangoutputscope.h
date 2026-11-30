#pragma once

#include <slang/text/SourceLocation.h>
#include <QSet>
#include <QString>

// A local edit still uses every input for elaboration. Only independent
// physical root buffers can be excluded from materializing a publication.
struct SlangOutputScope {
    QSet<uint32_t> excludedBuffers;
    QSet<QString> outputFiles;

    bool includes(slang::SourceLocation location) const {
        return !excludedBuffers.contains(location.buffer().getId());
    }
};
