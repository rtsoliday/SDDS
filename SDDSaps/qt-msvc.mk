# Qt 6.12.1 removed the helper for an MSVC compiler crash (C1001) in
# QNothrowHashable. MSVC 14.31 still needs it. Keep the installed kit intact
# and use a private include directory only for this compiler and Qt version.
ifeq ($(OS),Windows)
ifneq ($(filter cl cl.exe,$(notdir $(CXX))),)
ifneq ($(filter 14.31.%,$(VCToolsVersion)),)
ifneq ($(findstring 0x060c01,$(file <$(QT_DIR)/include/QtCore/qtcoreversion.h)),)
QT_HASH_HEADER := $(OBJ_DIR)/qt-msvc/QtCore/qhashfunctions.h
CPPFLAGS += -I$(OBJ_DIR)/qt-msvc
BUILD_GENERATED += $(QT_HASH_HEADER)
EXTRA_CXX_OBJ_DEPS += $(QT_HASH_HEADER)

$(QT_HASH_HEADER): $(QT_DIR)/include/QtCore/qhashfunctions.h | $(OBJ_DIR)
	mkdir -p $(dir $@)
	sed 's/^\(struct QNothrowHashable<T, std::enable_if_t<\)\(noexcept(qHash(.*)\)>>/inline constexpr bool QNothrowHashableHelper_v = \2;\ntemplate <typename T>\n\1QNothrowHashableHelper_v<T>>>/' "$<" > "$@.new"
	mv -f "$@.new" "$@"
endif
endif
endif
endif
