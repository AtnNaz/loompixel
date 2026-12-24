#include "database/TextFold.h"

namespace loom {

QString foldText(const QString& text)
{
    // Decomposed first: the capital I with a dot then folds like any other I.
    const QString decomposed = text.normalized(QString::NormalizationForm_KD).toCaseFolded();
    QString folded;
    folded.reserve(decomposed.size());
    for (const QChar c : decomposed) {
        if (c.category() == QChar::Mark_NonSpacing)
            continue;
        folded.append(c == QChar(0x0131) ? QChar(u'i') : c);
    }
    return folded;
}

} // namespace loom
