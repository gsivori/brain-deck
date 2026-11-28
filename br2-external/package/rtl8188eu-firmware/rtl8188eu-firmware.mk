################################################################################
#
# rtl8188eu-firmware
#
################################################################################

# One file from linux-firmware (the official GitLab mirror), not the whole
# multi-hundred-MB archive that Buildroot's linux-firmware package fetches.
RTL8188EU_FIRMWARE_VERSION = 20230117
RTL8188EU_FIRMWARE_SITE = https://gitlab.com/kernel-firmware/linux-firmware/-/raw/$(RTL8188EU_FIRMWARE_VERSION)/rtlwifi
RTL8188EU_FIRMWARE_SOURCE = rtl8188eufw.bin
RTL8188EU_FIRMWARE_EXTRA_DOWNLOADS = \
	https://gitlab.com/kernel-firmware/linux-firmware/-/raw/$(RTL8188EU_FIRMWARE_VERSION)/LICENCE.rtlwifi_firmware.txt
RTL8188EU_FIRMWARE_LICENSE = Redistributable, no modification permitted
RTL8188EU_FIRMWARE_LICENSE_FILES = LICENCE.rtlwifi_firmware.txt

define RTL8188EU_FIRMWARE_EXTRACT_CMDS
	cp $(RTL8188EU_FIRMWARE_DL_DIR)/rtl8188eufw.bin \
		$(RTL8188EU_FIRMWARE_DL_DIR)/LICENCE.rtlwifi_firmware.txt $(@D)/
endef

define RTL8188EU_FIRMWARE_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0644 $(@D)/rtl8188eufw.bin \
		$(TARGET_DIR)/lib/firmware/rtlwifi/rtl8188eufw.bin
endef

$(eval $(generic-package))
