#pragma once

#include <QDate>
#include <QString>
#include <QStringList>

#include <functional>
#include <optional>
#include <set>
#include <vector>

namespace loom {

struct BatchFile {
    QString path;
    /// Below the chosen folder in which the file was found; empty otherwise.
    QString subfolder;
};

/// File name patterns of the projects and images that can be opened.
[[nodiscard]] QStringList batchInputPatterns();

/// The files among `inputs` and in the folders among them, each once. Within a
/// folder they are sorted by name. Results of an earlier run are left out: files
/// in `outputFolder` when that lies inside a folder that is searched.
[[nodiscard]] std::vector<BatchFile> findBatchFiles(const QStringList& inputs, bool subfolders,
                                                    const QString& outputFolder,
                                                    const std::function<bool()>& cancelled = {});

/// Equal for two spellings of one file, whether or not it exists.
[[nodiscard]] QString fileKey(const QString& path);

/// Values for the placeholders of a file name pattern.
struct FileNameValues {
    QString name;  ///< {name}
    int index = 1; ///< {index}, padded with zeros to the length of `count`
    int count = 1;
    QString macro; ///< {macro}
    QDate date;    ///< {date}, as 2026-12-31
};

/// What is wrong with a pattern, or nothing.
[[nodiscard]] std::optional<QString> fileNamePatternProblem(const QString& pattern);
/// The file name without extension, valid on Windows, too. The pattern must be
/// valid.
[[nodiscard]] QString expandFileNamePattern(const QString& pattern, const FileNameValues& values);

enum class CollisionPolicy { Skip, Number, Overwrite };

/// Decides where a result goes.
class OutputNames {
public:
    /// `inputs` are never replaced, except a file by its own result if
    /// `mayReplaceInputs` is set and the policy is Overwrite.
    OutputNames(CollisionPolicy policy, bool mayReplaceInputs, const std::vector<BatchFile>& inputs);

    struct Target {
        QString path;
        bool exists = false;   ///< skip: the file is there already
        bool numbered = false; ///< not the name that was asked for
    };
    /// `folder` must exist. Each path is given only once: two results of one run
    /// never replace each other, whatever the policy.
    [[nodiscard]] Target next(const QString& folder, const QString& name, const QString& suffix, const QString& input);

private:
    CollisionPolicy m_policy;
    bool m_mayReplaceInputs;
    std::set<QString> m_inputs;
    std::set<QString> m_used;
};

} // namespace loom
