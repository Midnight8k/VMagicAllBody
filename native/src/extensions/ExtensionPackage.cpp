#include "extensions/ExtensionPackage.h"

#include "extensions/ManifestFields.h"
#include "extensions/ThemeFile.h"

#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QSet>
#include <QStringDecoder>

#include <algorithm>
#include <functional>
#include <stdexcept>

#include <fcntl.h>
#include <io.h>
#include <windows.h>

#include <miniz.h>

namespace {

const QString kManifestName = QStringLiteral("manifest.json");
const QString kDownloadMark = QStringLiteral(":Zone.Identifier"); // the NTFS stream Windows keeps the mark in
constexpr qint64 kMaxDownloadMark = 64 * 1024;
constexpr qint64 kMaxIconBytes = 4 * 1024 * 1024;
constexpr int kMaxIconSide = 1024; // larger pictures are not even decoded
constexpr unsigned kUnixTypeMask = 0170000;
constexpr unsigned kUnixLink = 0120000;

[[noreturn]] void fail(const QString &message)
{
    throw std::runtime_error(message.toStdString());
}

// miniz hands over a file's contents piece by piece.
using Writer = std::function<bool(const void *data, size_t size)>;

size_t writePiece(void *opaque, mz_uint64, const void *data, size_t size)
{
    return (*static_cast<Writer *>(opaque))(data, size) ? size : 0;
}

} // namespace

QPixmap readExtensionIcon(QIODevice &device)
{
    QImageReader reader(&device, "png"); // whatever it calls itself
    reader.setAutoDetectImageFormat(false);
    const QSize size = reader.size();
    if (!size.isValid() || size.width() > kMaxIconSide || size.height() > kMaxIconSide)
        return {};
    return QPixmap::fromImage(reader.read());
}

struct ExtensionPackage::Zip
{
    mz_zip_archive archive{};

    ~Zip()
    {
        if (archive.m_zip_mode != MZ_ZIP_MODE_INVALID)
            mz_zip_reader_end(&archive);
    }
    [[noreturn]] void failRead()
    {
        fail(QStringLiteral("the zip file is damaged or of an unknown kind (%1)")
                 .arg(QLatin1String(mz_zip_get_error_string(mz_zip_get_last_error(&archive)))));
    }
    mz_zip_archive_file_stat stat(unsigned index)
    {
        mz_zip_archive_file_stat info{};
        if (!mz_zip_reader_file_stat(&archive, index, &info))
            failRead();
        return info;
    }
    bool extract(unsigned index, Writer &writer)
    {
        return mz_zip_reader_extract_to_callback(&archive, index, writePiece, &writer, 0) != MZ_FALSE;
    }
};

ExtensionPackage::ExtensionPackage()
    : m_zip(std::make_unique<Zip>())
{
}

ExtensionPackage::~ExtensionPackage() = default;

std::unique_ptr<ExtensionPackage> ExtensionPackage::open(const QString &path, const QString &language, const QVersionNumber &appVersion,
                                                         QString *error, const Limits &limits)
{
    std::unique_ptr<ExtensionPackage> package(new ExtensionPackage);
    try {
        package->openFile(path, limits);
        package->readNames(limits);
        QString problem;
        package->m_manifest = ExtensionManifest::parse(package->readManifest(), language, appVersion, &problem);
        if (!package->m_manifest)
            fail(problem);
        for (const QString &needed : {package->m_manifest->program, package->m_manifest->icon}) {
            if (!needed.isEmpty() && std::none_of(package->m_files.cbegin(), package->m_files.cend(),
                                                  [&](const Entry &entry) { return entry.path == needed; }))
                fail(QStringLiteral("manifest.json names \"%1\", which is not in the package").arg(needed));
        }
        const auto reader = [&package](const QString &file, qint64 maxBytes) { return package->readFile(file, maxBytes); };
        const auto themes = ThemeFile::readAll(*package->m_manifest, reader, language, &problem);
        if (!themes)
            fail(problem);
        package->m_themes = *themes;
    } catch (const std::runtime_error &e) {
        if (error)
            *error = QString::fromUtf8(e.what());
        return nullptr;
    }
    return package;
}

void ExtensionPackage::openFile(const QString &path, const Limits &limits)
{
    const std::wstring native = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath()).toStdWString();
    // Not shared for writing or deleting: see open().
    const HANDLE handle = CreateFileW(native.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
        fail(QStringLiteral("cannot open the file: %1").arg(qt_error_string(static_cast<int>(GetLastError()))));
    const int descriptor = _open_osfhandle(reinterpret_cast<intptr_t>(handle), _O_RDONLY | _O_BINARY);
    if (descriptor < 0) {
        CloseHandle(handle);
        fail(QStringLiteral("cannot open the file"));
    }
    if (!m_file.open(descriptor, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
        _close(descriptor);
        fail(QStringLiteral("cannot open the file: %1").arg(m_file.errorString()));
    }
    if (m_file.size() > limits.packedBytes)
        fail(QStringLiteral("it is larger than %1 MB").arg(limits.packedBytes / (1024 * 1024)));
    if (QFile mark(path + kDownloadMark); mark.open(QIODevice::ReadOnly))
        m_downloadMark = mark.read(kMaxDownloadMark);

    m_zip->archive.m_pIO_opaque = &m_file;
    m_zip->archive.m_pRead = [](void *opaque, mz_uint64 offset, void *buffer, size_t size) -> size_t {
        auto *file = static_cast<QFile *>(opaque);
        if (!file->seek(static_cast<qint64>(offset)))
            return 0;
        return static_cast<size_t>(std::max<qint64>(0, file->read(static_cast<char *>(buffer), static_cast<qint64>(size))));
    };
    if (!mz_zip_reader_init(&m_zip->archive, static_cast<mz_uint64>(m_file.size()), 0))
        m_zip->failRead();
}

void ExtensionPackage::readNames(const Limits &limits)
{
    const unsigned count = mz_zip_reader_get_num_files(&m_zip->archive);
    if (count > static_cast<unsigned>(limits.files))
        fail(QStringLiteral("it has more than %1 files").arg(limits.files));
    m_maxUnpacked = limits.unpackedBytes;

    qint64 total = 0;
    QSet<QString> files;   // in lower case, as Windows does not tell Wave.exe from wave.exe
    QSet<QString> folders; // the same
    for (unsigned i = 0; i < count; ++i) {
        const mz_zip_archive_file_stat info = m_zip->stat(i);
        // A longer name than miniz keeps would arrive cut off, as a different name.
        const unsigned nameBytes = mz_zip_reader_get_filename(&m_zip->archive, i, nullptr, 0);
        QStringDecoder utf8(QStringDecoder::Utf8);
        QString path = utf8(QByteArrayView(info.m_filename));
        if (utf8.hasError() || nameBytes != std::strlen(info.m_filename) + 1)
            fail(QStringLiteral("file %1 has a name that is too long or not UTF-8").arg(i + 1));
        const bool isFolder = path.endsWith(QLatin1Char('/'));
        if (isFolder)
            path.chop(1);
        if (!isSafeRelativePath(path))
            fail(QStringLiteral("it contains the unsafe name \"%1\"").arg(path.left(200)));
        const unsigned unixType = (info.m_external_attr >> 16) & kUnixTypeMask;
        if (unixType == kUnixLink || (info.m_external_attr & FILE_ATTRIBUTE_REPARSE_POINT))
            fail(QStringLiteral("\"%1\" is a link").arg(path));
        if (info.m_is_encrypted || !info.m_is_supported)
            fail(QStringLiteral("\"%1\" is encrypted or packed in an unsupported way").arg(path));
        if (info.m_uncomp_size > static_cast<mz_uint64>(limits.unpackedBytes - total))
            fail(QStringLiteral("it unpacks to more than %1 MB").arg(limits.unpackedBytes / (1024 * 1024)));
        total += static_cast<qint64>(info.m_uncomp_size);

        const QString key = path.toCaseFolded();
        for (qsizetype slash = key.indexOf(QLatin1Char('/')); slash >= 0; slash = key.indexOf(QLatin1Char('/'), slash + 1))
            folders.insert(key.left(slash));
        if (isFolder) {
            folders.insert(key);
            m_folders.append(path);
        } else {
            if (files.contains(key))
                fail(QStringLiteral("it contains \"%1\" twice").arg(path));
            files.insert(key);
            m_files.append({i, path});
        }
    }
    if (files.intersects(folders))
        fail(QStringLiteral("a file and a folder have the same name"));
}

QByteArray ExtensionPackage::readManifest()
{
    if (std::none_of(m_files.cbegin(), m_files.cend(), [](const Entry &e) { return e.path == kManifestName; }))
        fail(QStringLiteral("there is no manifest.json at its top level"));
    const auto json = readFile(kManifestName, ExtensionManifest::kMaxBytes);
    if (!json)
        fail(QStringLiteral("manifest.json is damaged or larger than %1 KB").arg(ExtensionManifest::kMaxBytes / 1024));
    return *json;
}

std::optional<QByteArray> ExtensionPackage::readFile(const QString &path, qint64 maxBytes)
{
    const auto entry = std::find_if(m_files.cbegin(), m_files.cend(), [&path](const Entry &e) { return e.path == path; });
    if (entry == m_files.cend())
        return std::nullopt;
    QByteArray contents;
    Writer writer = [&contents, maxBytes](const void *data, size_t size) {
        if (contents.size() + static_cast<qint64>(size) > maxBytes)
            return false;
        contents.append(static_cast<const char *>(data), static_cast<qsizetype>(size));
        return true;
    };
    if (!m_zip->extract(entry->index, writer))
        return std::nullopt;
    return contents;
}

QPixmap ExtensionPackage::icon()
{
    QByteArray png = m_manifest->icon.isEmpty() ? QByteArray() : readFile(m_manifest->icon, kMaxIconBytes).value_or(QByteArray());
    QBuffer buffer(&png);
    return readExtensionIcon(buffer);
}

bool ExtensionPackage::unpack(const QString &folder, const std::atomic_bool &cancelled, QString *error)
{
    try {
        const QDir target(folder);
        if (target.exists() || !QDir().mkpath(folder))
            fail(QStringLiteral("cannot create %1").arg(QDir::toNativeSeparators(folder)));
        for (const QString &path : std::as_const(m_folders)) {
            if (!target.mkpath(path))
                fail(QStringLiteral("cannot create \"%1\"").arg(path));
        }
        qint64 total = 0; // what really comes out, whatever the zip says
        for (const Entry &entry : std::as_const(m_files)) {
            const QString path = target.filePath(entry.path);
            if (!target.mkpath(QFileInfo(entry.path).path()))
                fail(QStringLiteral("cannot create the folder of \"%1\"").arg(entry.path));
            // Never overwrites: a name that Windows takes for one that was already written ends the unpacking.
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
                fail(QStringLiteral("cannot write \"%1\": %2").arg(entry.path, file.errorString()));
            QString problem;
            Writer writer = [&](const void *data, size_t size) {
                total += static_cast<qint64>(size);
                if (cancelled)
                    problem = QStringLiteral("cancelled");
                else if (total > m_maxUnpacked)
                    problem = QStringLiteral("it unpacks to more than %1 MB").arg(m_maxUnpacked / (1024 * 1024));
                else if (file.write(static_cast<const char *>(data), static_cast<qint64>(size)) != static_cast<qint64>(size))
                    problem = QStringLiteral("cannot write \"%1\": %2").arg(entry.path, file.errorString());
                return problem.isEmpty();
            };
            const bool extracted = m_zip->extract(entry.index, writer);
            if (!problem.isEmpty())
                fail(problem);
            if (!extracted)
                fail(QStringLiteral("\"%1\" is damaged").arg(entry.path));
            if (!file.flush())
                fail(QStringLiteral("cannot write \"%1\": %2").arg(entry.path, file.errorString()));
            file.close();
            if (!m_downloadMark.isEmpty()
                && (path.endsWith(QLatin1String(".exe"), Qt::CaseInsensitive) || path.endsWith(QLatin1String(".dll"), Qt::CaseInsensitive))) {
                QFile mark(path + kDownloadMark);
                if (!mark.open(QIODevice::WriteOnly) || mark.write(m_downloadMark) != m_downloadMark.size())
                    qWarning("Cannot mark %s as downloaded: %s", qPrintable(path), qPrintable(mark.errorString()));
            }
        }
    } catch (const std::runtime_error &e) {
        if (error)
            *error = QString::fromUtf8(e.what());
        return false;
    }
    return true;
}
