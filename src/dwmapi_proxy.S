.section .bss
.align 8
.globl g_real_dwmapi_ptrs
g_real_dwmapi_ptrs:
    .space 44 * 8

.section .text
.macro DWM_THUNK name, idx
    .globl \name
    .def \name; .scl 2; .type 32; .endef
\name:
    lea g_real_dwmapi_ptrs(%rip), %rax
    jmp *(\idx * 8)(%rax)
.endm

DWM_THUNK Proxy_DllCanUnloadNow, 0
DWM_THUNK Proxy_DllGetClassObject, 1
DWM_THUNK Proxy_DwmAttachMilContent, 2
DWM_THUNK Proxy_DwmDefWindowProc, 3
DWM_THUNK Proxy_DwmDetachMilContent, 4
DWM_THUNK Proxy_DwmEnableBlurBehindWindow, 5
DWM_THUNK Proxy_DwmEnableComposition, 6
DWM_THUNK Proxy_DwmEnableMMCSS, 7
DWM_THUNK Proxy_DwmExtendFrameIntoClientArea, 8
DWM_THUNK Proxy_DwmFlush, 9
DWM_THUNK Proxy_DwmGetColorizationColor, 10
DWM_THUNK Proxy_DwmGetCompositionTimingInfo, 11
DWM_THUNK Proxy_DwmGetGraphicsStreamClient, 12
DWM_THUNK Proxy_DwmGetGraphicsStreamTransformHint, 13
DWM_THUNK Proxy_DwmGetTransportAttributes, 14
DWM_THUNK Proxy_DwmGetUnmetTabRequirements, 15
DWM_THUNK Proxy_DwmGetWindowAttribute, 16
DWM_THUNK Proxy_DwmInvalidateIconicBitmaps, 17
DWM_THUNK Proxy_DwmIsCompositionEnabled, 18
DWM_THUNK Proxy_DwmModifyPreviousDxFrameDuration, 19
DWM_THUNK Proxy_DwmQueryThumbnailSourceSize, 20
DWM_THUNK Proxy_DwmRegisterThumbnail, 21
DWM_THUNK Proxy_DwmRenderGesture, 22
DWM_THUNK Proxy_DwmSetDxFrameDuration, 23
DWM_THUNK Proxy_DwmSetIconicLivePreviewBitmap, 24
DWM_THUNK Proxy_DwmSetIconicThumbnail, 25
DWM_THUNK Proxy_DwmSetPresentParameters, 26
DWM_THUNK Proxy_DwmSetWindowAttribute, 27
DWM_THUNK Proxy_DwmShowContact, 28
DWM_THUNK Proxy_DwmTetherContact, 29
DWM_THUNK Proxy_DwmTetherTextContact, 30
DWM_THUNK Proxy_DwmTransitionOwnedWindow, 31
DWM_THUNK Proxy_DwmUnregisterThumbnail, 32
DWM_THUNK Proxy_DwmUpdateThumbnailProperties, 33
DWM_THUNK Proxy_DwmpAllocateSecurityDescriptor, 34
DWM_THUNK Proxy_DwmpDxGetWindowSharedSurface, 35
DWM_THUNK Proxy_DwmpDxUpdateWindowSharedSurface, 36
DWM_THUNK Proxy_DwmpDxgiIsThreadDesktopComposited, 37
DWM_THUNK Proxy_DwmpEnableDDASupport, 38
DWM_THUNK Proxy_DwmpFreeSecurityDescriptor, 39
DWM_THUNK Proxy_DwmpGetColorizationParameters, 40
DWM_THUNK Proxy_DwmpRenderFlick, 41
DWM_THUNK Proxy_DwmpSetColorizationParameters, 42
DWM_THUNK Proxy_DwmpUpdateProxyWindowForCapture, 43
