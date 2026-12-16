"""Kernel capabilities of the Fedora VM used by the memory-only tests."""
from contextlib import contextmanager, ExitStack
from unittest.mock import patch

from blivet.formats import fs, fslib
from blivet.tasks import availability
from gi.repository import GLib


@contextmanager
def filesystem_drivers():
    # A build container sees its host kernel but typically has no matching
    # /lib/modules. Both Anaconda versions need the same guest capabilities.
    drivers = sorted(set(fslib.kernel_filesystems) | {"btrfs", "ext4", "vfat", "xfs"})
    original = availability.BLOCKDEV_BTRFS.check_fn

    def btrfs_technology(tech, mode):
        # Still check that the plugin is loaded and report missing tools and
        # unsupported operations. Only the guest kernel module is simulated.
        try:
            return original(tech, mode)
        except GLib.Error as error:
            if error.message != "Kernel module 'btrfs' not available":
                raise
            return True

    with ExitStack() as stack:
        use = stack.enter_context
        use(patch.object(fslib, "kernel_filesystems", drivers))
        use(patch.object(fs, "AVAILABLE_FILESYSTEMS", drivers))
        use(patch.object(availability, "CACHE_AVAILABILITY", False))
        use(patch.object(availability.BLOCKDEV_BTRFS, "check_fn", btrfs_technology))
        yield
