LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := HLGHandling64
LOCAL_SRC_FILES := main.cpp mod/logger.cpp
LOCAL_C_INCLUDES := $(LOCAL_PATH) $(LOCAL_PATH)/aml-psdk $(LOCAL_PATH)/SAUtils
LOCAL_CXXFLAGS += -O2 -std=c++17 -DAML64
LOCAL_LDLIBS += -llog
include $(BUILD_SHARED_LIBRARY)
