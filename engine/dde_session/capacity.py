"""Remix capacity policy. All constants are MiB. Presentation never rounds back into requests."""
MIB = 1024 ** 2
DISK_MIB = 14 * 1024
ROOT_MIB = 12288
BOOT_MIB = 2560
ESP_MIB = 600
DATA_MIB = 2048
SWAP_SUGGESTION_LIMIT_MIB = 8192


def policy():
    return dict(disk=DISK_MIB, root=ROOT_MIB, boot=BOOT_MIB, esp=ESP_MIB,
                reuseEsp=ESP_MIB, data=DATA_MIB, swapSuggestionLimit=SWAP_SUGGESTION_LIMIT_MIB)
