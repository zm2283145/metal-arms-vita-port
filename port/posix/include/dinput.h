// dinput.h for POSIX builds. The port reads controllers through port/pc_input.cpp (MA_PC_INPUT), so
// fdx8padio.cpp's DirectInput path never runs; these declarations only let it compile.
// DirectInput8Create fails.
#pragma once
#include "windows.h"
#ifndef DIRECTINPUT_VERSION
#define DIRECTINPUT_VERSION 0x0800
#endif
#define DI_OK				S_OK
#define DIENUM_STOP			0
#define DIENUM_CONTINUE		1
#define DI8DEVCLASS_GAMECTRL 4
#define DIEDFL_ATTACHEDONLY	0x00000001
#define DISCL_EXCLUSIVE		0x00000001
#define DISCL_NONEXCLUSIVE	0x00000002
#define DISCL_FOREGROUND	0x00000004
#define DISCL_BACKGROUND	0x00000008
#define DIPH_DEVICE			0
#define DIPH_BYOFFSET		1
#define DIPH_BYID			2
#define DIDFT_AXIS			0x00000003
#define DIPROP_RANGE		((const GUID *)4)
typedef struct DIDEVICEINSTANCEA { DWORD dwSize; GUID guidInstance, guidProduct; DWORD dwDevType; CHAR tszInstanceName[260], tszProductName[260]; GUID guidFFDriver; WORD wUsagePage, wUsage; } DIDEVICEINSTANCEA, DIDEVICEINSTANCE;
typedef const DIDEVICEINSTANCE *LPCDIDEVICEINSTANCE;
typedef struct DIDEVICEOBJECTINSTANCEA { DWORD dwSize; GUID guidType; DWORD dwOfs, dwType, dwFlags; CHAR tszName[260]; DWORD dwFFMaxForce, dwFFForceResolution; WORD wCollectionNumber, wDesignatorIndex, wUsagePage, wUsage; DWORD dwDimension; WORD wExponent, wReportId; } DIDEVICEOBJECTINSTANCEA, DIDEVICEOBJECTINSTANCE;
typedef const DIDEVICEOBJECTINSTANCE *LPCDIDEVICEOBJECTINSTANCE;
typedef BOOL (*LPDIENUMDEVICESCALLBACK)( LPCDIDEVICEINSTANCE, LPVOID );
typedef BOOL (*LPDIENUMDEVICEOBJECTSCALLBACK)( LPCDIDEVICEOBJECTINSTANCE, LPVOID );
typedef struct DIDEVCAPS { DWORD dwSize, dwFlags, dwDevType, dwAxes, dwButtons, dwPOVs, dwFFSamplePeriod, dwFFMinTimeResolution, dwFirmwareRevision, dwHardwareRevision, dwFFDriverVersion; } DIDEVCAPS;
typedef struct DIPROPHEADER { DWORD dwSize, dwHeaderSize, dwObj, dwHow; } DIPROPHEADER;
typedef struct DIPROPRANGE { DIPROPHEADER diph; LONG lMin, lMax; } DIPROPRANGE;
typedef struct DIJOYSTATE2 {
	LONG lX, lY, lZ, lRx, lRy, lRz, rglSlider[2]; DWORD rgdwPOV[4]; BYTE rgbButtons[128];
	LONG lVX, lVY, lVZ, lVRx, lVRy, lVRz, rglVSlider[2], lAX, lAY, lAZ, lARx, lARy, lARz, rglASlider[2], lFX, lFY, lFZ, lFRx, lFRy, lFRz, rglFSlider[2];
} DIJOYSTATE2;
typedef struct DIDATAFORMAT { DWORD dwSize, dwObjSize, dwFlags, dwDataSize, dwNumObjs; void *rgodf; } DIDATAFORMAT;
static const DIDATAFORMAT c_dfDIJoystick2 = { sizeof(DIDATAFORMAT), 0, 0, sizeof(DIJOYSTATE2), 0, 0 };
static const GUID GUID_XAxis = {0}, GUID_YAxis = {0}, GUID_ZAxis = {0}, GUID_RxAxis = {0}, GUID_RyAxis = {0}, GUID_RzAxis = {0}, GUID_Slider = {0}, GUID_POV = {0};
static const GUID IID_IDirectInput8 = {0};
struct IDirectInputDevice8 : public IUnknown {
	virtual HRESULT GetCapabilities( DIDEVCAPS *p ) = 0;
	virtual HRESULT EnumObjects( LPDIENUMDEVICEOBJECTSCALLBACK pfn, LPVOID pv, DWORD nFlags ) = 0;
	virtual HRESULT GetProperty( const GUID *rguid, DIPROPHEADER *p ) = 0;
	virtual HRESULT SetProperty( const GUID *rguid, const DIPROPHEADER *p ) = 0;
	virtual HRESULT Acquire() = 0;
	virtual HRESULT Unacquire() = 0;
	virtual HRESULT GetDeviceState( DWORD nBytes, LPVOID p ) = 0;
	virtual HRESULT SetDataFormat( const DIDATAFORMAT *p ) = 0;
	virtual HRESULT SetCooperativeLevel( HWND h, DWORD nFlags ) = 0;
	virtual HRESULT Poll() = 0;
};
typedef IDirectInputDevice8 *LPDIRECTINPUTDEVICE8;
struct IDirectInput8 : public IUnknown {
	virtual HRESULT CreateDevice( const GUID &rguid, LPDIRECTINPUTDEVICE8 *pp, IUnknown *pOuter ) = 0;
	virtual HRESULT EnumDevices( DWORD nType, LPDIENUMDEVICESCALLBACK pfn, LPVOID pv, DWORD nFlags ) = 0;
};
typedef IDirectInput8 *LPDIRECTINPUT8;
static inline HRESULT DirectInput8Create( HINSTANCE, DWORD, const GUID &, LPVOID *pp, IUnknown * ) { if( pp ) *pp = 0; return E_FAIL; }
