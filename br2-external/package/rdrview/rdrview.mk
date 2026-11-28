################################################################################
#
# rdrview
#
################################################################################

RDRVIEW_VERSION = 0.1.5
RDRVIEW_SITE = $(call github,eafer,rdrview,v$(RDRVIEW_VERSION))
RDRVIEW_LICENSE = Apache-2.0
RDRVIEW_LICENSE_FILES = LICENSE
RDRVIEW_DEPENDENCIES = libcurl libxml2 libseccomp

# Its Makefile asks curl-config / xml2-config on the build host and git for
# the version: give it the target's flags and a fixed version instead.
define RDRVIEW_BUILD_CMDS
	printf '#define GIT_COMMIT\t"v%s"\n' $(RDRVIEW_VERSION) > $(@D)/src/version.h
	$(TARGET_CC) $(TARGET_CFLAGS) -DNDEBUG -fno-strict-aliasing \
		-I$(STAGING_DIR)/usr/include/libxml2 \
		-o $(@D)/rdrview $(@D)/src/*.c $(TARGET_LDFLAGS) \
		-lcurl -lxml2 -lseccomp -lm
endef

define RDRVIEW_INSTALL_TARGET_CMDS
	$(INSTALL) -D -m 0755 $(@D)/rdrview $(TARGET_DIR)/usr/bin/rdrview
endef

$(eval $(generic-package))
