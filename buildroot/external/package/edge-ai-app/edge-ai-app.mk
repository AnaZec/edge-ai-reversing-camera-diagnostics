EDGE_AI_APP_VERSION = local
EDGE_AI_APP_SITE = $(abspath $(BR2_EXTERNAL_EDGE_AI_PATH)/../..)
EDGE_AI_APP_SITE_METHOD = local
define EDGE_AI_APP_INSTALL_INIT_SYSV
	$(INSTALL) -D -m 0755 $(EDGE_AI_APP_PKGDIR)/S99edge-ai-app \
		$(TARGET_DIR)/etc/init.d/S99edge-ai-app
endef

ifeq ($(BR2_PACKAGE_EDGE_AI_APP_CAMERA_MONITOR),y)
EDGE_AI_APP_DEPENDENCIES += tensorflow-lite camera-health-smoke
EDGE_AI_APP_CONF_OPTS += -DEDGE_AI_ENABLE_TFLITE=ON -DCMAKE_SKIP_RPATH=ON
EDGE_AI_APP_OVERRIDE_SRCDIR_RSYNC_EXCLUSIONS += --exclude=/build/

define EDGE_AI_APP_INSTALL_CAMERA_MONITOR_FILES
	$(INSTALL) -D -m 0755 "$(BR2_EXTERNAL_EDGE_AI_PATH)/package/edge-ai-app/S95camera-health-monitor" "$(TARGET_DIR)/etc/init.d/S95camera-health-monitor"
	$(INSTALL) -D -m 0644 "$(BR2_EXTERNAL_EDGE_AI_PATH)/../../build/issue21-replay.gray" "$(TARGET_DIR)/usr/share/camera-health/replay.gray"
endef

EDGE_AI_APP_POST_INSTALL_TARGET_HOOKS += EDGE_AI_APP_INSTALL_CAMERA_MONITOR_FILES
endif

$(eval $(cmake-package))
