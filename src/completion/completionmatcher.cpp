#include "completionmatcher.h"

namespace {
bool matchSubsequence(const QString& text, const QString& lowerText,
                      const QString& lowerQuery, int* score = nullptr)
{
    qsizetype matched = 0;
    qsizetype previous = -1;
    int bonus = 0;
    const auto limit = qMin(text.size(), lowerText.size());
    for (qsizetype pos = 0; pos < limit && matched < lowerQuery.size(); ++pos) {
        if (lowerText.at(pos) != lowerQuery.at(matched))
            continue;
        if (score) {
            if (pos == 0 || lowerText.at(pos - 1) == QLatin1Char('_')
                         || lowerText.at(pos - 1) == QLatin1Char(' '))
                bonus += 50;
            if (pos > 0 && text.at(pos - 1).isLower() && text.at(pos).isUpper())
                bonus += 50;
            if (previous >= 0 && pos == previous + 1)
                bonus += 10;
            previous = pos;
        }
        ++matched;
    }
    if (matched != lowerQuery.size())
        return false;
    if (score)
        *score = 500 - text.size() + bonus;
    return true;
}
}

bool CompletionMatcher::matchesAbbreviation(const QString& text, const QString& abbreviation)
{
    if (abbreviation.isEmpty() || text.isEmpty())
        return false;
    const auto lowerText = text.toLower();
    const auto lowerQuery = abbreviation.toLower();
    return lowerText.startsWith(lowerQuery)
        || (abbreviation.size() <= text.size() && matchSubsequence(text, lowerText, lowerQuery));
}

int CompletionMatcher::completionItemScore(const QString& text, const QString& prefix)
{
    if (prefix.isEmpty())
        return 100;
    if (text.isEmpty())
        return 0;
    const auto lowerText = text.toLower();
    const auto lowerQuery = prefix.toLower();
    if (lowerText == lowerQuery)
        return 1000;
    if (lowerText.startsWith(lowerQuery))
        return 800 + (100 - prefix.size());
    if (lowerText.contains(lowerQuery))
        return 400 + (100 - text.size());
    int score = 0;
    if (prefix.size() <= text.size())
        matchSubsequence(text, lowerText, lowerQuery, &score);
    return score;
}
