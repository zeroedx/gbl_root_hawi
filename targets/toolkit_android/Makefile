BOOTMENU_DIR ?= ../../submodules/uefi/build

build:
	rm -rf build/toolkit build/toolkit_android.zip
	mkdir -p build/toolkit/bin build/toolkit/images
	cp -r resources/. build/toolkit/
	$(MAKE) -C ../../submodules/hawi_ta build_android
	$(MAKE) -C ../../submodules/hawi_image build_android
	$(MAKE) -C ../../submodules/patcher build_android
	$(MAKE) -C ../../submodules/ablfvextractor build_android
	$(MAKE) -C ../../submodules/magisk_tools build_android
	cp $(BOOTMENU_DIR)/BootMenu.efi build/toolkit/bootmenu.efi
	cp $(BOOTMENU_DIR)/MemPatchDrv.efi build/toolkit/mempatch.efi
	cp $(BOOTMENU_DIR)/Continue.efi build/toolkit/efisp/continue.efi
	cp $(BOOTMENU_DIR)/ArbTools.efi $(BOOTMENU_DIR)/BLTools.efi $(BOOTMENU_DIR)/RebootTools.efi build/toolkit/efisp/tools/
	cp ../../submodules/hawi_ta/build/hawi_ta_android build/toolkit/bin/hawi_ta
	cp ../../submodules/hawi_image/build/hawi_image_android build/toolkit/bin/hawi_image
	cp ../../submodules/patcher/build/patch_abl_android build/toolkit/bin/patch_abl
	cp ../../submodules/ablfvextractor/build/extractfv_android build/toolkit/bin/extractfv
	cp ../../submodules/magisk_tools/build/patch_tools build/toolkit/bin/patch_tools
	printf '%s\n' hawi-menu-v1 > build/toolkit/efisp/MENU.ID
	python3 ../../tools/strip_comments.py build/toolkit
	chmod 0755 build/toolkit/build.sh build/toolkit/bin/*
	cd build/toolkit && zip -r ../toolkit_android.zip .

clean:
	rm -rf build

.PHONY: build clean
