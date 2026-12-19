#ifndef LIBPARTEDMANAGER_H
#define LIBPARTEDMANAGER_H

#include "structs.h"

#include <QString>

// The restored UI never modifies partitions directly. Kept as a compile-time
// compatibility seam for the legacy partition model; partition writes are
// performed only by Anaconda through the privileged session.
class LibpartedManager
{
public:
    static LibpartedManager *instance();
    QString getPartitionPath(const SPartitionInfo &partInfo);
    bool setBIOSBootFlag(const SPartitionInfo &partInfo, QString &error);

private:
    LibpartedManager() = default;
};

#endif // LIBPARTEDMANAGER_H
