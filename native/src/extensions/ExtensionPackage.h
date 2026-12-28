#pragma once

#include "app/ThemeLook.h"
#include "extensions/ExtensionManifest.h"

#include <QFile>
#include <QPixmap>
#include <QString>
#include <QStringList>

#include <atomic>
#include <memory>
#include <optional>

// A .vmabext file: a zip with a manifest.json at its root (docs/extensions-design.md, section 3). Such files
// come from anywhere, so nothing in them is believed: a package with one bad name or size is refused whole.
class ExtensionPackage
{
public:
    struct Limits
    {
        qint64 packedBytes = 200LL * 1024 * 1024;
        qint64 unpackedBytes = 500LL * 1024 * 1024;
        int files = 5000;
    };

    // Checks the names, sizes and manifest without writing anything. The file cannot be changed by other
    // programs while the package is open, so what the user approves is what gets installed. Returns nullptr
    // and an explanation (in English, for the author) if it is not a valid package.
    static std::unique_ptr<ExtensionPackage> open(const QString &path, const QString &language, const QVersionNumber &appVersion,
                                                  QString *error, const Limits &limits);
    static std::unique_ptr<ExtensionPackage> open(const QString &path, const QString &language, const QVersionNumber &appVersion,
                                                  QString *error)
    {
        return open(path, language, appVersion, error, Limits());
    }
    ~ExtensionPackage();
    Q_DISABLE_COPY_MOVE(ExtensionPackage)

    const ExtensionManifest &manifest() const { return *m_manifest; }
    const QList<ThemeLook> &themes() const { return m_themes; } // of a package with themes; checked too
    QPixmap icon(); // null if there is none or it cannot be used

    // Writes the files into `folder`, which must not exist yet; on failure it may be left half filled.
    // Programs keep Windows' "downloaded from the internet" mark if the package has it. May run on any thread.
    bool unpack(const QString &folder, const std::atomic_bool &cancelled, QString *error);

private:
    struct Zip;
    struct Entry { unsigned index = 0; QString path; };

    ExtensionPackage();
    // These throw std::runtime_error.
    void openFile(const QString &path, const Limits &limits);
    void readNames(const Limits &limits);
    QByteArray readManifest();
    std::optional<QByteArray> readFile(const QString &path, qint64 maxBytes); // nullopt: not there, damaged or larger

    QFile m_file;
    std::unique_ptr<Zip> m_zip;
    std::optional<ExtensionManifest> m_manifest;
    QList<ThemeLook> m_themes;
    QList<Entry> m_files;
    QStringList m_folders;
    QByteArray m_downloadMark; // the file's Zone.Identifier, if any
    qint64 m_maxUnpacked = 0;
};

// The icon of an extension: a PNG of reasonable size, or null.
QPixmap readExtensionIcon(QIODevice &device);
