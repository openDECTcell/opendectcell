# SPDX-License-Identifier: GPL-2.0-only
include $(TOPDIR)/rules.mk
include $(INCLUDE_DIR)/kernel.mk

PKG_NAME:=lantiq-usif-uart
PKG_RELEASE:=1

PKG_SOURCE_PROTO:=git
PKG_SOURCE_URL:=https://github.com/openDECTcell/kmod-lantiq-usif-uart.git
PKG_SOURCE_DATE:=2026-12-16
PKG_SOURCE_VERSION:=9637c07b1535bd0030d594cd94f179a9edaafd96
PKG_MIRROR_HASH:=ab711b25297b08f5dbf735d2cebfd64eb7b2b75a9ad0f2016fd8427cd0f6b110

PKG_LICENSE:=GPL-2.0-or-later GPL-2.0-only
PKG_MAINTAINER:=ctandi <amo@ct.de>

include $(INCLUDE_DIR)/package.mk

define KernelPackage/lantiq-usif-uart
  SUBMENU:=Voice over IP
  TITLE:=Lantiq VR9 USIF UART (ttyUSIF)
  URL:=https://github.com/openDECTcell/kmod-lantiq-usif-uart
  DEPENDS:=@TARGET_lantiq_xrx200
  FILES:=$(PKG_BUILD_DIR)/src/lantiq_usif_uart.ko
endef

define KernelPackage/lantiq-usif-uart/description
  The Lantiq VR9 USIF as a UART, through /dev/ttyUSIF0. Used by opendectcell
  to load the DECT chip's firmware on the FRITZ!Box 7362 SL, whose chip
  is wired to the USIF. Not loaded at boot; its user loads it.
endef

define Build/Compile
	+$(KERNEL_MAKE) $(PKG_JOBS) M="$(PKG_BUILD_DIR)/src" modules
endef

$(eval $(call KernelPackage,lantiq-usif-uart))
