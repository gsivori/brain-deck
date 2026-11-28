################################################################################
#
# deck-launcher
#
################################################################################

DECK_LAUNCHER_VERSION = 1.0
DECK_LAUNCHER_SITE = $(BR2_EXTERNAL_BRAIN_DECK_PATH)/../launcher
DECK_LAUNCHER_SITE_METHOD = local
DECK_LAUNCHER_LICENSE = MIT

define DECK_LAUNCHER_BUILD_CMDS
	$(TARGET_MAKE_ENV) $(MAKE) -C $(@D) \
		CC="$(TARGET_CC)" CFLAGS="$(TARGET_CFLAGS)" LDFLAGS="$(TARGET_LDFLAGS)"
endef

define DECK_LAUNCHER_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/deck $(TARGET_DIR)/usr/bin/deck
	$(INSTALL) -D -m 0755 $(@D)/deckd $(TARGET_DIR)/usr/bin/deckd
	$(INSTALL) -D -m 0755 $(@D)/deck-term $(TARGET_DIR)/usr/bin/deck-term
	$(INSTALL) -D -m 0755 $(@D)/deck-voice $(TARGET_DIR)/usr/bin/deck-voice
	$(INSTALL) -D -m 0755 $(@D)/deck-dm $(TARGET_DIR)/usr/bin/deck-dm
endef

$(eval $(generic-package))
