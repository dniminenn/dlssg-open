# dlssg-open native: the NVML shim and the Vulkan layer, into out/.
# REAL_NVML: the driver's 64-bit libnvidia-ml.so.1 by absolute path. Found where the distributions put it (Debian and
# Ubuntu, Fedora, Arch); set it yourself for another place.
REAL_NVML ?= $(firstword $(wildcard /usr/lib/x86_64-linux-gnu/libnvidia-ml.so.1 /usr/lib64/libnvidia-ml.so.1 /usr/lib/libnvidia-ml.so.1))
ifeq ($(REAL_NVML),)
$(error libnvidia-ml.so.1 not found: set REAL_NVML=<its absolute path>)
endif
OUT ?= out
CFLAGS ?= -O2 -g
CXXFLAGS ?= -O2 -g

all: $(OUT)/libnvidia-ml.so.1 $(OUT)/libVkLayer_dlssg_open.so $(OUT)/VkLayer_dlssg_open.json

$(OUT):
	mkdir -p $(OUT)

# A link-time stand-in whose soname is the real library's absolute path, so the shim's DT_NEEDED names that path:
# a NEEDED of plain "libnvidia-ml.so.1" would resolve to the shim itself.
$(OUT)/.stub/realnvml.so: | $(OUT)
	mkdir -p $(OUT)/.stub
	echo 'void dlssg_open_nvml_stub(void) {}' | $(CC) -shared -fPIC -x c - -Wl,-soname,$(REAL_NVML) -o $@

# soname + nodelete: NGX dlcloses NVML after each query. The shim has to stay loaded and keep answering to the
# name, or the next dlopen("libnvidia-ml.so.1") matches the real library (still loaded, same soname) instead.
$(OUT)/libnvidia-ml.so.1: nvml_shim.c $(OUT)/.stub/realnvml.so
	$(CC) $(CFLAGS) -shared -fPIC -fvisibility=hidden -Wall -DREAL_NVML='"$(REAL_NVML)"' nvml_shim.c \
		-Wl,-soname,libnvidia-ml.so.1 -Wl,-z,nodelete -Wl,--no-as-needed $(OUT)/.stub/realnvml.so -ldl -o $@

$(OUT)/libVkLayer_dlssg_open.so: cubin_layer.cpp | $(OUT)
	$(CXX) $(CXXFLAGS) -std=c++17 -shared -fPIC -fvisibility=hidden -Wall cubin_layer.cpp -static-libstdc++ -static-libgcc -Wl,--exclude-libs,ALL -o $@

$(OUT)/VkLayer_dlssg_open.json: VkLayer_dlssg_open.json | $(OUT)
	cp $< $@

# The headless check: NGX's verdict on DLSS Frame Generation, the feature made and evaluated three times.
# NGX_SDK: NVIDIA's DLSS SDK (include/ and lib/libnvsdk_ngx.a), NVIDIA's own files under NVIDIA's license, not in this repository.
#   native/dlssg-open-run out/ngx_probe <folder with libnvidia-ngx-dlssg.so.*> eval
probe: $(OUT)/ngx_probe
$(OUT)/ngx_probe: probe/ngx_probe.cpp | $(OUT)
	$(CXX) $(CXXFLAGS) -std=c++17 -I$(NGX_SDK)/include probe/ngx_probe.cpp $(NGX_SDK)/lib/libnvsdk_ngx.a -lvulkan -ldl -lpthread -o $@

clean:
	rm -rf $(OUT)

.PHONY: all probe clean
