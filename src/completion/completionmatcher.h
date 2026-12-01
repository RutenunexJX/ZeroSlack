#ifndef COMPLETIONMATCHER_H
#define COMPLETIONMATCHER_H

#include <QString>

class CompletionMatcher
{
public:
    static bool matchesAbbreviation(const QString& text, const QString& abbreviation);
    static int completionItemScore(const QString& text, const QString& prefix);
};

#endif // COMPLETIONMATCHER_H
