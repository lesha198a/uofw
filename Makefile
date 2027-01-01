ROOT_DIR = $(PWD)

export ROOT_DIR

MODULES=debug syscon \
kd/amctrl kd/audio kd/audiocodec kd/avcodec kd/cert_loader kd/chkreg kd/chnnlsv kd/clockgen kd/codec kd/codepage kd/ctrl kd/dmacman kd/exceptionman kd/g729 kd/ge kd/hpremote kd/http_storage kd/idstorage \
kd/ifhandle kd/init kd/interruptman kd/iofilemgr kd/iofilemgr_dnas kd/irda kd/isofs kd/led kd/lflash_fatfmt kd/libaac kd/libatrac3plus kd/libdnas kd/libdnas_core kd/libgameupdate kd/libmp3 kd/libmp4 kd/libparse_http kd/libparse_uri kd/libupdown kd/loadcore kd/loadexec kd/lowio kd/mcctrl kd/mediaman kd/memab kd/memlmd kd/mesg_led \
kd/me_wrapper kd/mlnbridge_msapp kd/np kd/np_auth kd/np_campaign kd/np_commerce2 kd/np_core kd/np_inst kd/modulemgr kd/mpeg kd/mpegbase kd/openpsid kd/power kd/psheet kd/pspnet kd/pspnet_adhoc kd/pspnet_adhoc_discover kd/pspnet_adhoc_download kd/pspnet_adhoc_transfer_int kd/pspnet_inet kd/pspnet_resolver kd/pspnet_wispr kd/rtc kd/sc_sascore kd/sircs kd/sysmem kd/systimer kd/threadman kd/umdcache kd/usbacc kd/usbcam \
kd/usbmic kd/usbstor kd/usbstorboot kd/usersystemlib kd/vaudio kd/videocodec kd/vshbridge_msapp kd/wlanfirm

all: $(MODULES)

utils:
	@$(MAKE) -C $@

$(MODULES): utils
	@$(MAKE) -C "src/$@"

clean:
	@$(foreach module, $(MODULES), $(MAKE) -C "src/$(module)" $@;)
	@$(MAKE) -C utils $@

mrproper: clean
	@$(MAKE) -C utils $@

.PHONY: utils clean mrproper

