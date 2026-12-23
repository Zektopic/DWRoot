# Out-of-tree DFRoot module for non-GKI vendor kernels (Linux 4.14, Samsung
# Exynos 9611 / SM-M215F). Build with:
#
#   make -C lkm/nongki KERNEL_SRC=/path/to/vendor/kernel ARCH=arm64 \
#        CC=clang CROSS_COMPILE=aarch64-linux-gnu- modules
#
# The vendor kernel tree must be configured and fully built once so its
# Module.symvers contains the CRCs required by CONFIG_MODVERSIONS=y.

obj-m += dfroot.o
ccflags-y += -Os -fno-asynchronous-unwind-tables -fno-unwind-tables

clean:
	$(MAKE) -C $(KERNEL_SRC) M=$(CURDIR) ARCH=$(ARCH) clean
	rm -f dfroot.lds

.PHONY: clean
