<!-- SPDX-License-Identifier: MIT -->
# Drivers

| Folder | What | State |
|---|---|---|
| [spi-hid/](spi-hid/) | portable library for the internal keyboard and trackpad (SPI), with host tests; shared by the Windows driver and the EDK2 probe | works on the QEMU bench; our firmware read typed keys with it on the M1 on 2026-12-27 |
| [windows/WatariSpiHid/](windows/WatariSpiHid/) | Windows driver on top of that library | types on the QEMU bench; loads on the M1, does not type there yet (F-61) |
| [ans-storport/](ans-storport/), [dart/](dart/), [pep/](pep/) | internal SSD, IOMMU, power management | empty placeholders |

Host tests: `make -C drivers/spi-hid test` and `make -C drivers/windows/WatariSpiHid test`. Open work: [#48](https://github.com/ZonatedCord/WatariBoot/issues/48), [#126](https://github.com/ZonatedCord/WatariBoot/issues/126).
