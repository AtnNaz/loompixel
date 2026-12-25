#pragma once

#include "core/Result.h"

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QVersionNumber>

#include <functional>
#include <memory>

class QCryptographicHash;
class QFile;
class QNetworkAccessManager;
class QNetworkReply;

namespace loom {

/// A published version of the program.
struct Release {
    QVersionNumber version;
    QString notes; ///< written by hand; show it as plain text
    QUrl page;
    // The package for this computer. Without one, only the page can be shown.
    QUrl file;
    qint64 size = 0;
    QByteArray sha256;

    [[nodiscard]] bool hasPackage() const { return !sha256.isEmpty(); }
};

/// Where versions are published. Files from any other place are refused.
struct UpdateSource {
    QUrl latest;       ///< description of the latest release, as GitHub's API gives it
    QString pages;     ///< what the address of a release page starts with
    QString downloads; ///< what the address of a package starts with

    [[nodiscard]] static UpdateSource gitHub();
};

/// End of the name of the package that this program can install by itself. Empty where
/// it cannot: on Linux, and where the user may not write to the folder of the program.
[[nodiscard]] QString installablePackage();

[[nodiscard]] Result<Release> parseRelease(const QByteArray& json, const UpdateSource& source, const QString& package);

/// Asks for the latest version and downloads it. One thing at a time; a new request
/// takes the place of the one before, whose callback is then not called.
class Updater final : public QObject {
    Q_OBJECT

public:
    /// Packages are kept in `folder`, of which everything else is deleted.
    Updater(UpdateSource source, QString package, QString folder, QObject* parent = nullptr);
    ~Updater() override;

    using Checked = std::function<void(const Result<Release>&)>;
    using Downloaded = std::function<void(const Result<QString>& path)>;

    /// ErrorCode::FileNotFound if nothing has been published yet.
    void check(Checked done);
    /// Gives the path of the package after comparing its checksum.
    void download(const Release& release, Downloaded done);
    void cancel();

Q_SIGNALS:
    void progress(qint64 received, qint64 total);

private:
    QNetworkReply* get(const QUrl& url);

    UpdateSource m_source;
    QString m_package;
    QString m_folder;
    QNetworkAccessManager* m_network;
    QNetworkReply* m_reply = nullptr;
    std::unique_ptr<QFile> m_file;
};

/// Whether the file is the one with this checksum.
[[nodiscard]] bool hasChecksum(const QString& path, const QByteArray& sha256);

/// Starts a helper that waits until this program has ended, installs the package over
/// `program` (the .app or .exe) and starts it. Call it right before the end.
[[nodiscard]] bool installWhenClosed(const QString& package, const QString& program);
/// The .app or .exe that is running.
[[nodiscard]] QString runningProgram();

} // namespace loom
