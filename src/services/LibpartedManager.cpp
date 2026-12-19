#include "LibpartedManager.h"

LibpartedManager *LibpartedManager::instance()
{
    static LibpartedManager manager;
    return &manager;
}

QString LibpartedManager::getPartitionPath(const SPartitionInfo &partInfo)
{
    return partInfo.path;
}

bool LibpartedManager::setBIOSBootFlag(const SPartitionInfo &, QString &error)
{
    error = QStringLiteral("Direct partition writes are disabled in the desktop process.");
    return false;
}
