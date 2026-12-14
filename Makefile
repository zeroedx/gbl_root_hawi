submodule_uefi_clean:
	cd submodules/uefi && make clean
submodule_patcher_clean:
	cd submodules/patcher && make clean
submodule_ablfvextractor_clean:
	cd submodules/ablfvextractor && make clean
clean_submodules: submodule_uefi_clean submodule_patcher_clean submodule_ablfvextractor_clean

target_magisk_module_clean:
	cd targets/magisk_module && make clean

clean: target_magisk_module_clean clean_submodules

target_magisk_module:
	cd targets/magisk_module && make build

.PHONY: clean clean_submodules target_magisk_module target_magisk_module_clean
