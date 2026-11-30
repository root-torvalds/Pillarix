#pragma once

#include <QByteArray>
#include <QIcon>
#include <QString>
#include <QVector>
#include <cstdint>

struct PxFsEntry {
    QString  name;
    bool     isDir = false;
    uint64_t size  = 0;
    int64_t  mtime = 0;
    uint32_t mode  = 0;
};

namespace PxFs {

QVector<PxFsEntry> listDir(const QString& path);
bool statEntry(const QString& path, PxFsEntry& out);
bool isDir(const QString& path);
bool exists(const QString& path);
QByteArray readFile(const QString& path, int maxBytes = 65536);
bool writeFile(const QString& path, const QByteArray& data);
bool mkdir(const QString& path);
bool removeRecursive(const QString& path);
bool copyRecursive(const QString& src, const QString& dst);
bool moveItem(const QString& src, const QString& dst);
bool duplicateItem(const QString& path);
int  launchApp(const QString& path);
int  launchAppArgs(const QString& path, const QString& args);

QString joinPath(const QString& dir, const QString& name);
QString parentPath(const QString& path);
QString baseName(const QString& path);
QString formatSize(uint64_t bytes);
QString formatTime(int64_t mtime);
QString formatPermissions(uint32_t mode, bool isDir);
QString fileTypeLabel(const PxFsEntry& entry);
QIcon   iconForEntry(const PxFsEntry& entry);

} // namespace PxFs
