#include "macros/BatchFiles.h"

#include "fileio/ImageFile.h"

#include <QCollator>
#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QLatin1StringView>

#include <algorithm>
#include <utility>

namespace loom {
namespace {

using namespace Qt::StringLiterals;

constexpr int kMaxFileNameLength = 180;
constexpr auto kForbidden = "<>:\"/\\|?*"_L1;

struct Text {
    Q_DECLARE_TR_FUNCTIONS(Batch)
};

/// Calls `text` for plain parts and `placeholder` for names in braces. False if
/// the braces do not match.
template <typename OnText, typename OnPlaceholder>
bool scanPattern(const QString& pattern, OnText text, OnPlaceholder placeholder)
{
    qsizetype position = 0;
    while (position < pattern.size()) {
        const qsizetype open = pattern.indexOf(u'{', position);
        const QString plain = pattern.mid(position, open < 0 ? -1 : open - position);
        if (plain.contains(u'}'))
            return false;
        text(plain);
        if (open < 0)
            return true;
        const qsizetype close = pattern.indexOf(u'}', open);
        if (close < 0)
            return false;
        placeholder(pattern.mid(open + 1, close - open - 1));
        position = close + 1;
    }
    return true;
}

bool isForbidden(QChar c) { return c.unicode() < 32 || QString(kForbidden).contains(c); }

/// Windows reserves these, also with an extension.
bool isDeviceName(const QString& name)
{
    const QString stem = name.section(u'.', 0, 0).trimmed().toUpper();
    if (QStringList{u"CON"_s, u"PRN"_s, u"AUX"_s, u"NUL"_s}.contains(stem))
        return true;
    return stem.size() == 4 && (stem.startsWith("COM"_L1) || stem.startsWith("LPT"_L1)) && stem.at(3).isDigit();
}

bool isInside(const QString& path, const QString& folderKey) { return fileKey(path).startsWith(folderKey + u'/'); }

} // namespace

QStringList batchInputPatterns()
{
    QStringList patterns{u"*.loompixel"_s, u"*.png"_s, u"*.jpg"_s, u"*.jpeg"_s, u"*.bmp"_s};
    if (isImageFormatAvailable(ImageFormat::Tiff))
        patterns << u"*.tif"_s << u"*.tiff"_s;
    return patterns;
}

QString fileKey(const QString& path)
{
    const QFileInfo info(path);
    QString key = info.canonicalFilePath(); // empty if there is no such file
    if (key.isEmpty()) {
        const QString folder = QFileInfo(info.absolutePath()).canonicalFilePath();
        key = QDir(folder.isEmpty() ? QDir::cleanPath(info.absolutePath()) : folder).filePath(info.fileName());
    }
    key = key.normalized(QString::NormalizationForm_C);
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    key = key.toCaseFolded();
#endif
    return key;
}

std::vector<BatchFile> findBatchFiles(const QStringList& inputs, bool subfolders, const QString& outputFolder,
                                      const std::function<bool()>& cancelled)
{
    QCollator order;
    order.setNumericMode(true);
    order.setCaseSensitivity(Qt::CaseInsensitive);
    std::vector<BatchFile> files;
    std::set<QString> seen;
    const QString output = outputFolder.isEmpty() ? QString() : fileKey(outputFolder);
    for (const QString& input : inputs) {
        if (!QFileInfo(input).isDir()) {
            if (seen.insert(fileKey(input)).second)
                files.push_back({QFileInfo(input).absoluteFilePath(), {}});
            continue;
        }
        const QDir folder(QFileInfo(input).absoluteFilePath());
        const bool skipOutput = !output.isEmpty() && isInside(outputFolder, fileKey(input));
        std::vector<BatchFile> found;
        QDirIterator it(folder.path(), batchInputPatterns(), QDir::Files,
                        subfolders ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
        while (it.hasNext()) {
            if (cancelled && cancelled())
                return files;
            const QString path = it.next();
            if (skipOutput && isInside(path, output))
                continue;
            QString subfolder = folder.relativeFilePath(QFileInfo(path).absolutePath());
            if (subfolder == "."_L1)
                subfolder.clear();
            found.push_back({path, std::move(subfolder)});
        }
        std::sort(found.begin(), found.end(), [&](const BatchFile& a, const BatchFile& b) {
            if (a.subfolder != b.subfolder)
                return order.compare(a.subfolder, b.subfolder) < 0;
            return order.compare(QFileInfo(a.path).fileName(), QFileInfo(b.path).fileName()) < 0;
        });
        for (BatchFile& file : found) {
            if (seen.insert(fileKey(file.path)).second)
                files.push_back(std::move(file));
        }
    }
    return files;
}

std::optional<QString> fileNamePatternProblem(const QString& pattern)
{
    if (pattern.trimmed().isEmpty())
        return Text::tr("The file name must not be empty.");
    bool allowed = true;
    QString unknown;
    const bool matched = scanPattern(
        pattern, [&](const QString& text) { allowed = allowed && std::none_of(text.begin(), text.end(), isForbidden); },
        [&](const QString& name) {
            if (!QStringList{u"name"_s, u"index"_s, u"macro"_s, u"date"_s}.contains(name))
                unknown = name;
        });
    if (!matched)
        return Text::tr("The braces in the file name do not match.");
    if (!unknown.isNull())
        return Text::tr("“{%1}” is not known. Use {name}, {index}, {macro} or {date}.").arg(unknown);
    if (!allowed)
        return Text::tr("A file name must not contain any of these characters: %1").arg(QString(kForbidden));
    return std::nullopt;
}

QString expandFileNamePattern(const QString& pattern, const FileNameValues& values)
{
    QString result;
    scanPattern(
        pattern, [&](const QString& text) { result += text; },
        [&](const QString& name) {
            if (name == "name"_L1)
                result += values.name;
            else if (name == "index"_L1)
                result += QString::number(values.index).rightJustified(QString::number(values.count).size(), u'0');
            else if (name == "macro"_L1)
                result += values.macro;
            else if (name == "date"_L1)
                result += values.date.toString(Qt::ISODate);
        });
    std::replace_if(result.begin(), result.end(), isForbidden, QChar(u'-'));
    result = result.left(kMaxFileNameLength);
    // Windows drops points and spaces at the end.
    while (result.endsWith(u'.') || result.endsWith(u' '))
        result.chop(1);
    result = result.trimmed();
    if (result.isEmpty())
        return u"_"_s;
    return isDeviceName(result) ? u'_' + result : result;
}

OutputNames::OutputNames(CollisionPolicy policy, bool mayReplaceInputs, const std::vector<BatchFile>& inputs)
    : m_policy(policy), m_mayReplaceInputs(mayReplaceInputs)
{
    for (const BatchFile& file : inputs)
        m_inputs.insert(fileKey(file.path));
}

OutputNames::Target OutputNames::next(const QString& folder, const QString& name, const QString& suffix,
                                      const QString& input)
{
    const auto pathFor = [&](int number) {
        const QString extra = number < 2 ? QString() : u'-' + QString::number(number);
        return QDir(folder).filePath(name + extra + u'.' + suffix);
    };
    const auto isFree = [&](const QString& path, const QString& key) {
        return !m_used.contains(key) && !m_inputs.contains(key) && !QFileInfo::exists(path);
    };
    QString path = pathFor(1);
    QString key = fileKey(path);
    if (!m_used.contains(key)) {
        const bool isInput = m_inputs.contains(key);
        if (QFileInfo::exists(path) && m_policy == CollisionPolicy::Skip)
            return {path, true, false};
        const bool mayReplace = m_policy == CollisionPolicy::Overwrite
            && (!isInput || (m_mayReplaceInputs && key == fileKey(input)));
        if (mayReplace || isFree(path, key)) {
            m_used.insert(key);
            return {path, false, false};
        }
    }
    for (int number = 2;; ++number) {
        path = pathFor(number);
        key = fileKey(path);
        // Also with "overwrite": a file with such a name is not what was meant.
        if (isFree(path, key)) {
            m_used.insert(key);
            return {path, false, true};
        }
    }
}

} // namespace loom
