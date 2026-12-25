#include "application/Updates.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QProcessEnvironment>
#include <QSysInfo>

#include <algorithm>
#include <utility>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace loom {
namespace {

using namespace Qt::StringLiterals;

constexpr qint64 kDescriptionLimit = 4 * 1024 * 1024;
constexpr qint64 kPackageLimit = 1024 * 1024 * 1024;
constexpr int kTimeoutMs = 30'000; ///< without any data

Error damaged() { return {ErrorCode::CorruptData, "The description of the new version is not valid."}; }

bool startsWith(const QUrl& url, const QString& prefix)
{
    // ".." and the like are resolved first, as the server would.
    return url.isValid() && url.adjusted(QUrl::NormalizePathSegments).toString(QUrl::FullyEncoded).startsWith(prefix);
}

} // namespace

UpdateSource UpdateSource::gitHub()
{
    return {QUrl(u"https://api.github.com/repos/AtnNaz/loompixel/releases/latest"_s),
            u"https://github.com/AtnNaz/loompixel/releases/"_s, u"https://github.com/AtnNaz/loompixel/releases/download/"_s};
}

QString runningProgram()
{
#ifdef Q_OS_MACOS
    QDir folder(QCoreApplication::applicationDirPath()); // LoomPixel.app/Contents/MacOS
    if (folder.cdUp() && folder.cdUp() && folder.dirName().endsWith(u".app"_s))
        return folder.absolutePath();
#endif
    return QCoreApplication::applicationFilePath();
}

QString installablePackage()
{
#if defined(Q_OS_WIN)
    return QSysInfo::buildCpuArchitecture() == u"x86_64"_s ? u"-windows-x64.msi"_s : QString();
#elif defined(Q_OS_MACOS)
    const QFileInfo program(runningProgram());
    if (!program.isBundle() || !QFileInfo(program.absolutePath()).isWritable())
        return {};
    return u"-macos-%1.dmg"_s.arg(QSysInfo::buildCpuArchitecture());
#else
    return {};
#endif
}

Result<Release> parseRelease(const QByteArray& json, const UpdateSource& source, const QString& package)
{
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    Release release;
    QString tag = root[u"tag_name"_s].toString();
    if (tag.startsWith(u'v'))
        tag.remove(0, 1);
    qsizetype end = 0;
    release.version = QVersionNumber::fromString(tag, &end);
    release.page = QUrl(root[u"html_url"_s].toString());
    if (release.version.segmentCount() != 3 || end != tag.size() || !startsWith(release.page, source.pages))
        return damaged();
    release.notes = root[u"body"_s].toString().left(20'000);
    if (package.isEmpty())
        return release;
    const QJsonArray assets = root[u"assets"_s].toArray();
    for (const QJsonValue& value : assets) {
        const QJsonObject asset = value.toObject();
        if (asset[u"name"_s].toString().compare(u"loompixel-"_s + tag + package, Qt::CaseInsensitive) != 0)
            continue;
        const QUrl file(asset[u"browser_download_url"_s].toString());
        const qint64 size = asset[u"size"_s].toInteger();
        const QString digest = asset[u"digest"_s].toString();
        const QByteArray sha256 = QByteArray::fromHex(digest.sliced(std::min<qsizetype>(7, digest.size())).toLatin1());
        if (!startsWith(file, source.downloads) || size <= 0 || size > kPackageLimit || !digest.startsWith(u"sha256:"_s) || sha256.size() != 32)
            break; // the page is still useful
        release.file = file;
        release.size = size;
        release.sha256 = sha256;
        break;
    }
    return release;
}

Updater::Updater(UpdateSource source, QString package, QString folder, QObject* parent)
    : QObject(parent)
    , m_source(std::move(source))
    , m_package(std::move(package))
    , m_folder(std::move(folder))
    , m_network(new QNetworkAccessManager(this))
{
    m_network->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
    m_network->setTransferTimeout(kTimeoutMs);
}

Updater::~Updater() { cancel(); }

void Updater::cancel()
{
    if (QNetworkReply* reply = std::exchange(m_reply, nullptr)) {
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
    if (m_file) {
        m_file->remove();
        m_file.reset();
    }
}

QNetworkReply* Updater::get(const QUrl& url)
{
    cancel();
    QNetworkRequest request(url);
    // GitHub asks for a name. Nothing about the computer or the user is sent.
    request.setHeader(QNetworkRequest::UserAgentHeader, u"LoomPixel"_s);
    request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    m_reply = m_network->get(request);
    return m_reply;
}

void Updater::check(Checked done)
{
    QNetworkReply* reply = get(m_source.latest);
    connect(reply, &QNetworkReply::downloadProgress, this, [reply](qint64 received, qint64) {
        if (received > kDescriptionLimit)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, done = std::move(done)] {
        m_reply = nullptr;
        reply->deleteLater();
        if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 404)
            done(Error{ErrorCode::FileNotFound, "No version has been published yet."});
        else if (reply->error() != QNetworkReply::NoError)
            done(Error{ErrorCode::ReadFailed, reply->errorString().toStdString()});
        else
            done(parseRelease(reply->readAll(), m_source, m_package));
    });
}

void Updater::download(const Release& release, Downloaded done)
{
    cancel();
    QDir folder(m_folder);
    folder.removeRecursively(); // packages of earlier versions
    const QString path = folder.filePath(QFileInfo(release.file.path()).fileName());
    m_file = std::make_unique<QFile>(path);
    if (!release.hasPackage() || !folder.mkpath(u"."_s) || !m_file->open(QIODevice::WriteOnly)) {
        const std::string reason = m_file->errorString().toStdString();
        m_file.reset();
        // Not from within the call, like every other result.
        QMetaObject::invokeMethod(this, [done = std::move(done), reason] { done(Error{ErrorCode::WriteFailed, reason}); }, Qt::QueuedConnection);
        return;
    }
    // get() would cancel, and with that delete the new file.
    std::unique_ptr<QFile> file = std::move(m_file);
    QNetworkReply* reply = get(release.file);
    m_file = std::move(file);

    struct State {
        QCryptographicHash hash{QCryptographicHash::Sha256};
        qint64 received = 0;
        std::string error;
    };
    auto state = std::make_shared<State>();
    const auto take = [this, reply, state, size = release.size] {
        const QByteArray data = reply->readAll();
        if (!state->error.empty() || data.isEmpty())
            return;
        state->received += data.size();
        state->hash.addData(data);
        if (state->received > size)
            state->error = "The downloaded file is not the one that was published.";
        else if (m_file->write(data) != data.size())
            state->error = m_file->errorString().toStdString();
        if (state->error.empty())
            Q_EMIT progress(state->received, size);
        else
            reply->abort();
    };
    connect(reply, &QNetworkReply::readyRead, this, take);
    connect(reply, &QNetworkReply::finished, this, [this, reply, state, take, release, done = std::move(done)] {
        if (reply->error() == QNetworkReply::NoError)
            take();
        m_reply = nullptr;
        reply->deleteLater();
        const std::unique_ptr<QFile> written = std::move(m_file);
        if (state->error.empty() && reply->error() != QNetworkReply::NoError)
            state->error = reply->errorString().toStdString();
        if (state->error.empty() && !written->flush())
            state->error = written->errorString().toStdString();
        if (state->error.empty() && (state->received != release.size || state->hash.result() != release.sha256))
            state->error = "The downloaded file is not the one that was published.";
        written->close();
        if (!state->error.empty()) {
            written->remove();
            done(Error{ErrorCode::ReadFailed, state->error});
            return;
        }
        done(written->fileName());
    });
}

bool hasChecksum(const QString& path, const QByteArray& sha256)
{
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return file.open(QIODevice::ReadOnly) && hash.addData(&file) && hash.result() == sha256;
}

bool installWhenClosed(const QString& package, const QString& program)
{
    [[maybe_unused]] const auto script = [](const QString& name) {
        QFile file(u":/loompixel/update/"_s + name);
        return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
    };
    QProcess process;
#if defined(Q_OS_WIN)
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(u"LOOM_UPDATE_PROCESS"_s, QString::number(QCoreApplication::applicationPid()));
    environment.insert(u"LOOM_UPDATE_PACKAGE"_s, QDir::toNativeSeparators(package));
    environment.insert(u"LOOM_UPDATE_PROGRAM"_s, QDir::toNativeSeparators(program));
    process.setProcessEnvironment(environment);
    // By its full path, so that no other program of this name is started.
    wchar_t system[MAX_PATH] = {};
    GetSystemDirectoryW(system, MAX_PATH);
    process.setProgram(QString::fromWCharArray(system) + u"\\WindowsPowerShell\\v1.0\\powershell.exe"_s);
    process.setArguments({u"-NoProfile"_s, u"-NonInteractive"_s, u"-Command"_s, script(u"install-windows.ps1"_s)});
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* arguments) { arguments->flags |= CREATE_NO_WINDOW; });
#elif defined(Q_OS_MACOS)
    process.setProgram(u"/bin/sh"_s);
    process.setArguments({u"-c"_s, script(u"install-macos.sh"_s), u"sh"_s, QString::number(QCoreApplication::applicationPid()), package, program});
#else
    Q_UNUSED(package)
    Q_UNUSED(program)
    return false;
#endif
    process.setWorkingDirectory(QDir::rootPath()); // the folder of the program must be free
    return process.startDetached();
}

} // namespace loom
