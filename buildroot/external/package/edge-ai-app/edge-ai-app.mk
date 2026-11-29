EDGE_AI_APP_VERSION = local
EDGE_AI_APP_SITE = $(abspath $(BR2_EXTERNAL_EDGE_AI_PATH)/../..)
EDGE_AI_APP_SITE_METHOD = local
define EDGE_AI_APP_INSTALL_INIT_SYSV
	$(INSTALL) -D -m 0755 $(EDGE_AI_APP_PKGDIR)/S99edge-ai-app \
		$(TARGET_DIR)/etc/init.d/S99edge-ai-app
endef

$(eval $(cmake-package))
