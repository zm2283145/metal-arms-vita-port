// win32_posix.h - the Win32 API subset the engine and the port layer use, for POSIX builds.
// Declarations only; port/posix/win32_posix.cpp implements them on POSIX (files, time, threads,
// environment, ini files). Window/GDI types exist so headers compile; the POSIX platform layer
// does not create Win32 windows. Values match the Windows SDK.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef UINT_PTR WPARAM;
typedef LONG_PTR LPARAM;
typedef LONG_PTR LRESULT;
typedef WORD ATOM;
typedef HANDLE HCURSOR, HICON, HBRUSH, HMENU, HFONT, HBITMAP, HGDIOBJ, HGLOBAL, HRSRC, HHOOK, HKL;
typedef const char *LPCTSTR;
typedef char *LPTSTR;
typedef char TCHAR;
typedef wchar_t *LPWCH;
typedef BYTE *LPBYTE;
typedef BOOL *LPBOOL;
typedef void *FARPROC;
typedef LONG *PLONG;
typedef struct SECURITY_ATTRIBUTES *LPSECURITY_ATTRIBUTES;
typedef DWORD (WINAPI *LPTHREAD_START_ROUTINE)( LPVOID );
typedef LRESULT (*WNDPROC)( HWND, UINT, WPARAM, LPARAM );

#define CALLBACK
#define APIENTRY
#define FAR
#define NEAR
#define _T(x)				x
#define TEXT(x)				x

#ifndef MAKEWORD
	#define MAKEWORD(a, b)		((WORD)(((BYTE)(a)) | ((WORD)((BYTE)(b))) << 8))
	#define MAKELONG(a, b)		((LONG)(((WORD)(a)) | ((DWORD)((WORD)(b))) << 16))
	#define LOWORD(l)			((WORD)((DWORD_PTR)(l) & 0xffff))
	#define HIWORD(l)			((WORD)((DWORD_PTR)(l) >> 16))
	#define LOBYTE(w)			((BYTE)((DWORD_PTR)(w) & 0xff))
	#define HIBYTE(w)			((BYTE)((DWORD_PTR)(w) >> 8))
#endif
typedef ULONG_PTR DWORD_PTR;


typedef struct _FILETIME { DWORD dwLowDateTime, dwHighDateTime; } FILETIME, *LPFILETIME, *PFILETIME;
typedef struct _SYSTEMTIME { WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; } SYSTEMTIME, *LPSYSTEMTIME;

typedef struct _OVERLAPPED {
	ULONG_PTR Internal, InternalHigh;
	union { struct { DWORD Offset, OffsetHigh; }; PVOID Pointer; };
	HANDLE hEvent;
} OVERLAPPED, *LPOVERLAPPED;
typedef void (WINAPI *LPOVERLAPPED_COMPLETION_ROUTINE)( DWORD dwErrorCode, DWORD dwBytes, LPOVERLAPPED pOverlapped );

typedef struct _WIN32_FIND_DATAA {
	DWORD dwFileAttributes; FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
	DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
	CHAR cFileName[260]; CHAR cAlternateFileName[14];
} WIN32_FIND_DATAA, *LPWIN32_FIND_DATAA;
typedef struct _WIN32_FIND_DATAW {
	DWORD dwFileAttributes; FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
	DWORD nFileSizeHigh, nFileSizeLow, dwReserved0, dwReserved1;
	WCHAR cFileName[260]; WCHAR cAlternateFileName[14];
} WIN32_FIND_DATAW, *LPWIN32_FIND_DATAW;
typedef WIN32_FIND_DATAA WIN32_FIND_DATA;
typedef struct _WIN32_FILE_ATTRIBUTE_DATA {
	DWORD dwFileAttributes; FILETIME ftCreationTime, ftLastAccessTime, ftLastWriteTime;
	DWORD nFileSizeHigh, nFileSizeLow;
} WIN32_FILE_ATTRIBUTE_DATA, *LPWIN32_FILE_ATTRIBUTE_DATA;
typedef enum _GET_FILEEX_INFO_LEVELS { GetFileExInfoStandard, GetFileExMaxInfoLevel } GET_FILEEX_INFO_LEVELS;

typedef struct _CRITICAL_SECTION_PORT { void *pImpl; } CRITICAL_SECTION, *LPCRITICAL_SECTION;

typedef struct _EXCEPTION_POINTERS EXCEPTION_POINTERS, *PEXCEPTION_POINTERS;
typedef LONG (WINAPI *LPTOP_LEVEL_EXCEPTION_FILTER)( PEXCEPTION_POINTERS );

// Errors / return codes
#define NO_ERROR						0
#define ERROR_SUCCESS					0
#define ERROR_FILE_NOT_FOUND			2
#define ERROR_PATH_NOT_FOUND			3
#define ERROR_ACCESS_DENIED				5
#define ERROR_INVALID_HANDLE			6
#define ERROR_NOT_ENOUGH_MEMORY			8
#define ERROR_HANDLE_EOF				38
#define ERROR_FILE_EXISTS				80
#define ERROR_ALREADY_EXISTS			183
#define ERROR_IO_PENDING				997
#define ERROR_DISK_FULL					112
#define ERROR_NO_MORE_FILES				18
#ifndef INVALID_HANDLE_VALUE
#define INVALID_HANDLE_VALUE			((HANDLE)(LONG_PTR)-1)
#endif
#define INVALID_FILE_SIZE				((DWORD)0xFFFFFFFF)
#define INVALID_SET_FILE_POINTER		((DWORD)-1)
#define INVALID_FILE_ATTRIBUTES			((DWORD)-1)
#define INFINITE						0xFFFFFFFF
#define WAIT_IO_COMPLETION				0x000000C0

// Files
#define GENERIC_READ					0x80000000
#define GENERIC_WRITE					0x40000000
#define FILE_SHARE_READ					0x00000001
#define FILE_SHARE_WRITE				0x00000002
#define FILE_SHARE_DELETE				0x00000004
#define CREATE_NEW						1
#define CREATE_ALWAYS					2
#define OPEN_EXISTING					3
#define OPEN_ALWAYS						4
#define TRUNCATE_EXISTING				5
#define FILE_ATTRIBUTE_READONLY			0x00000001
#define FILE_ATTRIBUTE_HIDDEN			0x00000002
#define FILE_ATTRIBUTE_SYSTEM			0x00000004
#define FILE_ATTRIBUTE_DIRECTORY		0x00000010
#define FILE_ATTRIBUTE_ARCHIVE			0x00000020
#define FILE_ATTRIBUTE_NORMAL			0x00000080
#define FILE_FLAG_WRITE_THROUGH			0x80000000
#define FILE_FLAG_OVERLAPPED			0x40000000
#define FILE_FLAG_NO_BUFFERING			0x20000000
#define FILE_FLAG_RANDOM_ACCESS			0x10000000
#define FILE_FLAG_SEQUENTIAL_SCAN		0x08000000
#define FILE_BEGIN						0
#define FILE_CURRENT					1
#define FILE_END						2
#define MOVEFILE_REPLACE_EXISTING		0x00000001
#define MOVEFILE_COPY_ALLOWED			0x00000002
#define MOVEFILE_WRITE_THROUGH			0x00000008

// Virtual keys used by the code (Win32 values)
#define VK_BACK		0x08
#define VK_TAB		0x09
#define VK_RETURN	0x0D
#define VK_SHIFT	0x10
#define VK_CONTROL	0x11
#define VK_MENU		0x12
#define VK_ESCAPE	0x1B
#define VK_SPACE	0x20
#define VK_LEFT		0x25
#define VK_UP		0x26
#define VK_RIGHT	0x27
#define VK_DOWN		0x28

#define MB_OK				0x00000000
#define MB_ICONERROR		0x00000010
#define MB_ICONWARNING		0x00000030
#define MB_TOPMOST			0x00040000

// Kernel
DWORD   GetLastError( void );
void    SetLastError( DWORD nError );
DWORD   GetTickCount( void );
ULONGLONG GetTickCount64( void );
BOOL    QueryPerformanceCounter( LARGE_INTEGER *pCount );
BOOL    QueryPerformanceFrequency( LARGE_INTEGER *pFreq );
void    Sleep( DWORD nMilliseconds );
DWORD   SleepEx( DWORD nMilliseconds, BOOL bAlertable );
void    OutputDebugStringA( LPCSTR psz );
#define OutputDebugString OutputDebugStringA
DWORD   GetEnvironmentVariableA( LPCSTR pszName, LPSTR pszBuf, DWORD nSize );
DWORD   GetEnvironmentVariableW( LPCWSTR pszName, LPWSTR pszBuf, DWORD nSize );
BOOL    SetEnvironmentVariableA( LPCSTR pszName, LPCSTR pszValue );
DWORD   GetCurrentThreadId( void );
DWORD   GetCurrentProcessId( void );
HKL     GetKeyboardLayout( DWORD nThread );
int     MessageBoxA( HWND hWnd, LPCSTR pszText, LPCSTR pszCaption, UINT nType );
#define MessageBox MessageBoxA
LONG    InterlockedIncrement( volatile LONG *p );
LONG    InterlockedDecrement( volatile LONG *p );
LONG    InterlockedExchange( volatile LONG *p, LONG v );
LONG    InterlockedCompareExchange( volatile LONG *p, LONG v, LONG cmp );
LONG    InterlockedExchangeAdd( volatile LONG *p, LONG v );

// Synchronisation / threads
void    InitializeCriticalSection( LPCRITICAL_SECTION p );
void    DeleteCriticalSection( LPCRITICAL_SECTION p );
void    EnterCriticalSection( LPCRITICAL_SECTION p );
void    LeaveCriticalSection( LPCRITICAL_SECTION p );
BOOL    TryEnterCriticalSection( LPCRITICAL_SECTION p );
HANDLE  CreateEventA( LPSECURITY_ATTRIBUTES pAttr, BOOL bManualReset, BOOL bInitialState, LPCSTR pszName );
#define CreateEvent CreateEventA
BOOL    SetEvent( HANDLE h );
BOOL    ResetEvent( HANDLE h );
HANDLE  CreateSemaphoreA( LPSECURITY_ATTRIBUTES pAttr, LONG nInitial, LONG nMax, LPCSTR pszName );
#define CreateSemaphore CreateSemaphoreA
BOOL    ReleaseSemaphore( HANDLE h, LONG nRelease, LPLONG pnPrevious );
DWORD   WaitForSingleObject( HANDLE h, DWORD nMilliseconds );
DWORD   WaitForSingleObjectEx( HANDLE h, DWORD nMilliseconds, BOOL bAlertable );
DWORD   WaitForMultipleObjects( DWORD nCount, const HANDLE *ph, BOOL bWaitAll, DWORD nMilliseconds );
HANDLE  CreateThread( LPSECURITY_ATTRIBUTES pAttr, SIZE_T nStack, LPTHREAD_START_ROUTINE pfn, LPVOID pArg, DWORD nFlags, LPDWORD pnId );
BOOL    SetThreadPriority( HANDLE h, int nPriority );
BOOL    GetExitCodeThread( HANDLE h, LPDWORD pnCode );
BOOL    CloseHandle( HANDLE h );
#define THREAD_PRIORITY_NORMAL			0
#define THREAD_PRIORITY_ABOVE_NORMAL	1
#define THREAD_PRIORITY_HIGHEST			2
#define THREAD_PRIORITY_BELOW_NORMAL	(-1)
#define THREAD_PRIORITY_LOWEST			(-2)
#define THREAD_PRIORITY_TIME_CRITICAL	15
#define STILL_ACTIVE					259

// Files (paths are UTF-8 for the A forms and UTF-16 for the W forms)
HANDLE  CreateFileA( LPCSTR pszName, DWORD nAccess, DWORD nShare, LPSECURITY_ATTRIBUTES pAttr, DWORD nCreation, DWORD nFlags, HANDLE hTemplate );
HANDLE  CreateFileW( LPCWSTR pszName, DWORD nAccess, DWORD nShare, LPSECURITY_ATTRIBUTES pAttr, DWORD nCreation, DWORD nFlags, HANDLE hTemplate );
#define CreateFile CreateFileA
BOOL    ReadFile( HANDLE h, LPVOID pBuf, DWORD nBytes, LPDWORD pnRead, LPOVERLAPPED pOv );
BOOL    WriteFile( HANDLE h, LPCVOID pBuf, DWORD nBytes, LPDWORD pnWritten, LPOVERLAPPED pOv );
BOOL    ReadFileEx( HANDLE h, LPVOID pBuf, DWORD nBytes, LPOVERLAPPED pOv, LPOVERLAPPED_COMPLETION_ROUTINE pfn );
BOOL    GetOverlappedResult( HANDLE h, LPOVERLAPPED pOv, LPDWORD pnBytes, BOOL bWait );
BOOL    CancelIo( HANDLE h );
DWORD   SetFilePointer( HANDLE h, LONG nDist, PLONG pnDistHigh, DWORD nMethod );
BOOL    SetFilePointerEx( HANDLE h, LARGE_INTEGER nDist, LARGE_INTEGER *pnNew, DWORD nMethod );
DWORD   GetFileSize( HANDLE h, LPDWORD pnHigh );
BOOL    GetFileSizeEx( HANDLE h, LARGE_INTEGER *pnSize );
BOOL    SetEndOfFile( HANDLE h );
BOOL    FlushFileBuffers( HANDLE h );
BOOL    DeleteFileA( LPCSTR pszName );
BOOL    DeleteFileW( LPCWSTR pszName );
#define DeleteFile DeleteFileA
BOOL    CopyFileA( LPCSTR pszFrom, LPCSTR pszTo, BOOL bFailIfExists );
BOOL    CopyFileW( LPCWSTR pszFrom, LPCWSTR pszTo, BOOL bFailIfExists );
BOOL    MoveFileExA( LPCSTR pszFrom, LPCSTR pszTo, DWORD nFlags );
BOOL    MoveFileExW( LPCWSTR pszFrom, LPCWSTR pszTo, DWORD nFlags );
BOOL    CreateDirectoryA( LPCSTR pszName, LPSECURITY_ATTRIBUTES pAttr );
BOOL    CreateDirectoryW( LPCWSTR pszName, LPSECURITY_ATTRIBUTES pAttr );
#define CreateDirectory CreateDirectoryA
BOOL    RemoveDirectoryA( LPCSTR pszName );
BOOL    RemoveDirectoryW( LPCWSTR pszName );
DWORD   GetFileAttributesA( LPCSTR pszName );
DWORD   GetFileAttributesW( LPCWSTR pszName );
#define GetFileAttributes GetFileAttributesA
BOOL    GetFileAttributesExA( LPCSTR pszName, GET_FILEEX_INFO_LEVELS nLevel, LPVOID pInfo );
BOOL    GetFileAttributesExW( LPCWSTR pszName, GET_FILEEX_INFO_LEVELS nLevel, LPVOID pInfo );
HANDLE  FindFirstFileA( LPCSTR pszPattern, LPWIN32_FIND_DATAA pData );
HANDLE  FindFirstFileW( LPCWSTR pszPattern, LPWIN32_FIND_DATAW pData );
BOOL    FindNextFileA( HANDLE h, LPWIN32_FIND_DATAA pData );
BOOL    FindNextFileW( HANDLE h, LPWIN32_FIND_DATAW pData );
#define FindFirstFile FindFirstFileA
#define FindNextFile FindNextFileA
BOOL    FindClose( HANDLE h );
DWORD   GetFullPathNameA( LPCSTR pszName, DWORD nBuf, LPSTR pszBuf, LPSTR *ppszFilePart );
DWORD   GetFullPathNameW( LPCWSTR pszName, DWORD nBuf, LPWSTR pszBuf, LPWSTR *ppszFilePart );
DWORD   GetCurrentDirectoryA( DWORD nBuf, LPSTR pszBuf );
BOOL    SetCurrentDirectoryA( LPCSTR pszDir );
DWORD   GetModuleFileNameA( HMODULE h, LPSTR pszBuf, DWORD nSize );
void    GetLocalTime( LPSYSTEMTIME pTime );
void    GetSystemTime( LPSYSTEMTIME pTime );
BOOL    FileTimeToSystemTime( const FILETIME *pFileTime, LPSYSTEMTIME pTime );
BOOL    SystemTimeToFileTime( const SYSTEMTIME *pTime, LPFILETIME pFileTime );

// Ini files (the port's settings file)
DWORD   GetPrivateProfileStringA( LPCSTR pszSection, LPCSTR pszKey, LPCSTR pszDefault, LPSTR pszOut, DWORD nSize, LPCSTR pszFile );
UINT    GetPrivateProfileIntA( LPCSTR pszSection, LPCSTR pszKey, INT nDefault, LPCSTR pszFile );
BOOL    WritePrivateProfileStringA( LPCSTR pszSection, LPCSTR pszKey, LPCSTR pszValue, LPCSTR pszFile );

// ---------------------------------------------------------------------------------------------
// Windowing / GDI. The POSIX builds have no Win32 windows: these let fdx8vid.cpp and fdx8loop.cpp
// compile unchanged. The platform layer (port/posix) answers them: one fake top-level window whose
// size is the display, an empty message queue except for WM_QUIT, GDI calls that do nothing.
// ---------------------------------------------------------------------------------------------
typedef struct tagMSG { HWND hwnd; UINT message; WPARAM wParam; LPARAM lParam; DWORD time; POINT pt; } MSG, *LPMSG;
typedef struct tagWNDCLASSA {
	UINT style; WNDPROC lpfnWndProc; int cbClsExtra, cbWndExtra; HINSTANCE hInstance; HICON hIcon;
	HCURSOR hCursor; HBRUSH hbrBackground; LPCSTR lpszMenuName, lpszClassName;
} WNDCLASSA, WNDCLASS, *LPWNDCLASS;
typedef struct tagWINDOWPLACEMENT { UINT length, flags, showCmd; POINT ptMinPosition, ptMaxPosition; RECT rcNormalPosition; } WINDOWPLACEMENT;
typedef struct _ICONINFO { BOOL fIcon; DWORD xHotspot, yHotspot; HBITMAP hbmMask, hbmColor; } ICONINFO, *PICONINFO;
typedef struct tagBITMAP { LONG bmType, bmWidth, bmHeight, bmWidthBytes; WORD bmPlanes, bmBitsPixel; LPVOID bmBits; } BITMAP;
#pragma pack(push, 2)
typedef struct tagBITMAPFILEHEADER { WORD bfType; DWORD bfSize; WORD bfReserved1, bfReserved2; DWORD bfOffBits; } BITMAPFILEHEADER;
#pragma pack(pop)
typedef struct tagBITMAPINFOHEADER {
	DWORD biSize; LONG biWidth, biHeight; WORD biPlanes, biBitCount; DWORD biCompression, biSizeImage;
	LONG biXPelsPerMeter, biYPelsPerMeter; DWORD biClrUsed, biClrImportant;
} BITMAPINFOHEADER;
typedef struct tagRGBQUAD { BYTE rgbBlue, rgbGreen, rgbRed, rgbReserved; } RGBQUAD;
typedef struct tagBITMAPINFO { BITMAPINFOHEADER bmiHeader; RGBQUAD bmiColors[1]; } BITMAPINFO;
typedef struct _MEMORYSTATUS_PORT {
	DWORD dwLength, dwMemoryLoad; SIZE_T dwTotalPhys, dwAvailPhys, dwTotalPageFile, dwAvailPageFile, dwTotalVirtual, dwAvailVirtual;
} MEMORYSTATUS_PORT;
#define MEMORYSTATUS MEMORYSTATUS_PORT		// windows_base.h's MEMORYSTATUS lacks the fields
#define LPMEMORYSTATUS MEMORYSTATUS_PORT *

#define MAKEINTRESOURCE(i)	((LPCSTR)(ULONG_PTR)(WORD)(i))
#define IDC_ARROW			MAKEINTRESOURCE(32512)
#define IDI_APPLICATION		MAKEINTRESOURCE(32512)
#define IDOK				1
#define IDCANCEL			2
#define IDYES				6
#define IDNO				7
#define MB_OKCANCEL			0x00000001
#define MB_YESNO			0x00000004
#define MB_ICONSTOP			MB_ICONERROR
#define MB_ICONINFORMATION	0x00000040
#define MB_SETFOREGROUND	0x00010000
#define BLACK_BRUSH			4
#define BI_RGB				0
#define DIB_RGB_COLORS		0
#define CW_USEDEFAULT		((int)0x80000000)
#define HWND_TOP			((HWND)0)
#define HWND_TOPMOST		((HWND)-1)
#define HWND_NOTOPMOST		((HWND)-2)
#define SWP_NOSIZE			0x0001
#define SWP_NOMOVE			0x0002
#define SWP_NOZORDER		0x0004
#define SWP_SHOWWINDOW		0x0040
#define SWP_FRAMECHANGED	0x0020
#define SW_HIDE				0
#define SW_SHOWNORMAL		1
#define SW_SHOW				5
#define SW_MINIMIZE			6
#define SW_RESTORE			9
#define SIZE_MINIMIZED		1
#define GWL_STYLE			(-16)
#define GWL_EXSTYLE			(-20)
#define GWLP_WNDPROC		(-4)
#define GWLP_USERDATA		(-21)
#define GCLP_HCURSOR		(-12)
#define GCLP_HICON			(-14)
#define WS_OVERLAPPED		0x00000000L
#define WS_POPUP			0x80000000L
#define WS_VISIBLE			0x10000000L
#define WS_CAPTION			0x00C00000L
#define WS_SYSMENU			0x00080000L
#define WS_THICKFRAME		0x00040000L
#define WS_MINIMIZEBOX		0x00020000L
#define WS_MAXIMIZEBOX		0x00010000L
#define WS_OVERLAPPEDWINDOW	(WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX)
#define WS_EX_TOPMOST		0x00000008L
#define WS_EX_APPWINDOW		0x00040000L
#define CS_HREDRAW			0x0002
#define CS_VREDRAW			0x0001
#define CS_OWNDC			0x0020
#define PM_NOREMOVE			0x0000
#define PM_REMOVE			0x0001
#define HTCLIENT			1
#define SPI_GETWORKAREA				0x0030
#define SPI_SETSCREENSAVEACTIVE		0x0011
#define SC_SIZE				0xF000
#define SC_MOVE				0xF010
#define SC_MINIMIZE			0xF020
#define SC_MAXIMIZE			0xF030
#define SC_KEYMENU			0xF100
#define SC_SCREENSAVE		0xF140
#define SC_MONITORPOWER		0xF170
#define PBT_APMQUERYSUSPEND		0x0000
#define PBT_APMRESUMESUSPEND	0x0007
#define WM_NULL				0x0000
#define WM_CREATE			0x0001
#define WM_DESTROY			0x0002
#define WM_MOVE				0x0003
#define WM_SIZE				0x0005
#define WM_ACTIVATE			0x0006
#define WM_SETFOCUS			0x0007
#define WM_KILLFOCUS		0x0008
#define WM_PAINT			0x000F
#define WM_CLOSE			0x0010
#define WM_QUIT				0x0012
#define WM_ERASEBKGND		0x0014
#define WM_ACTIVATEAPP		0x001C
#define WA_INACTIVE			0
#define WA_ACTIVE			1
#define MK_LBUTTON			0x0001
#define MK_RBUTTON			0x0002
#define MK_SHIFT			0x0004
#define MK_CONTROL			0x0008
#define MK_MBUTTON			0x0010
#ifndef MAKELPARAM
	#define MAKELPARAM(l, h)	((LPARAM)(DWORD)MAKELONG(l, h))
	#define MAKEWPARAM(l, h)	((WPARAM)(DWORD)MAKELONG(l, h))
#endif
#define WM_SETCURSOR		0x0020
#define WM_GETMINMAXINFO	0x0024
#define WM_NCHITTEST		0x0084
#define WM_NCACTIVATE		0x0086
#define WM_KEYDOWN			0x0100
#define WM_KEYUP			0x0101
#define WM_CHAR				0x0102
#define WM_SYSKEYDOWN		0x0104
#define WM_SYSKEYUP			0x0105
#define WM_SYSCOMMAND		0x0112
#define WM_MOUSEMOVE		0x0200
#define WM_LBUTTONDOWN		0x0201
#define WM_LBUTTONUP		0x0202
#define WM_RBUTTONDOWN		0x0204
#define WM_RBUTTONUP		0x0205
#define WM_MOUSEWHEEL		0x020A
#define WM_POWERBROADCAST	0x0218
#define WM_INPUT			0x00FF
#define WM_USER				0x0400

LRESULT DefWindowProcA( HWND h, UINT nMsg, WPARAM w, LPARAM l );
#define DefWindowProc DefWindowProcA
LRESULT CallWindowProcA( WNDPROC pfn, HWND h, UINT nMsg, WPARAM w, LPARAM l );
#define CallWindowProc CallWindowProcA
ATOM    RegisterClassA( const WNDCLASSA *pClass );
#define RegisterClass RegisterClassA
BOOL    UnregisterClassA( LPCSTR pszClass, HINSTANCE h );
HWND    CreateWindowExA( DWORD nExStyle, LPCSTR pszClass, LPCSTR pszName, DWORD nStyle, int x, int y, int w, int h, HWND hParent, HMENU hMenu, HINSTANCE hInst, LPVOID pParam );
#define CreateWindowEx CreateWindowExA
#define CreateWindowA( cls, name, style, x, y, w, h, parent, menu, inst, param ) CreateWindowExA( 0, cls, name, style, x, y, w, h, parent, menu, inst, param )
#define CreateWindow CreateWindowA
BOOL    DestroyWindow( HWND h );
BOOL    ShowWindow( HWND h, int nCmd );
BOOL    UpdateWindow( HWND h );
BOOL    MoveWindow( HWND h, int x, int y, int w, int hgt, BOOL bRepaint );
BOOL    SetWindowPos( HWND h, HWND hAfter, int x, int y, int cx, int cy, UINT nFlags );
BOOL    GetWindowRect( HWND h, LPRECT pRect );
BOOL    GetClientRect( HWND h, LPRECT pRect );
BOOL    AdjustWindowRect( LPRECT pRect, DWORD nStyle, BOOL bMenu );
BOOL    AdjustWindowRectEx( LPRECT pRect, DWORD nStyle, BOOL bMenu, DWORD nExStyle );
BOOL    ClientToScreen( HWND h, LPPOINT pPt );
BOOL    ScreenToClient( HWND h, LPPOINT pPt );
BOOL    GetWindowPlacement( HWND h, WINDOWPLACEMENT *p );
BOOL    SetWindowPlacement( HWND h, const WINDOWPLACEMENT *p );
HWND    GetParent( HWND h );
HWND    GetForegroundWindow( void );
BOOL    SetForegroundWindow( HWND h );
HWND    SetFocus( HWND h );
HWND    GetFocus( void );
HWND    SetActiveWindow( HWND h );
BOOL    IsIconic( HWND h );
BOOL    IsWindow( HWND h );
BOOL    SetWindowTextA( HWND h, LPCSTR psz );
#define SetWindowText SetWindowTextA
LONG    GetWindowLongA( HWND h, int nIndex );
LONG    SetWindowLongA( HWND h, int nIndex, LONG nValue );
LONG_PTR GetWindowLongPtrA( HWND h, int nIndex );
LONG_PTR SetWindowLongPtrA( HWND h, int nIndex, LONG_PTR nValue );
ULONG_PTR SetClassLongPtrA( HWND h, int nIndex, LONG_PTR nValue );
#define GetWindowLong GetWindowLongA
#define SetWindowLong SetWindowLongA
#define GetWindowLongPtr GetWindowLongPtrA
#define SetWindowLongPtr SetWindowLongPtrA
#define SetClassLongPtr SetClassLongPtrA
BOOL    PeekMessageA( LPMSG pMsg, HWND h, UINT nMin, UINT nMax, UINT nRemove );
BOOL    GetMessageA( LPMSG pMsg, HWND h, UINT nMin, UINT nMax );
#define PeekMessage PeekMessageA
#define GetMessage GetMessageA
BOOL    TranslateMessage( const MSG *pMsg );
LRESULT DispatchMessageA( const MSG *pMsg );
#define DispatchMessage DispatchMessageA
BOOL    PostMessageA( HWND h, UINT nMsg, WPARAM w, LPARAM l );
LRESULT SendMessageA( HWND h, UINT nMsg, WPARAM w, LPARAM l );
BOOL    PostThreadMessageA( DWORD nThread, UINT nMsg, WPARAM w, LPARAM l );
#define PostMessage PostMessageA
#define SendMessage SendMessageA
#define PostThreadMessage PostThreadMessageA
void    PostQuitMessage( int nExitCode );
HCURSOR LoadCursorA( HINSTANCE h, LPCSTR pszName );
HICON   LoadIconA( HINSTANCE h, LPCSTR pszName );
#define LoadCursor LoadCursorA
#define LoadIcon LoadIconA
HCURSOR SetCursor( HCURSOR h );
int     ShowCursor( BOOL bShow );
BOOL    GetCursorPos( LPPOINT pPt );
BOOL    SetCursorPos( int x, int y );
BOOL    ClipCursor( const RECT *pRect );
HWND    SetCapture( HWND h );
BOOL    ReleaseCapture( void );
HICON   CreateIconIndirect( PICONINFO p );
BOOL    DestroyIcon( HICON h );
BOOL    DestroyCursor( HCURSOR h );
BOOL    SetRect( LPRECT p, int l, int t, int r, int b );
BOOL    SystemParametersInfoA( UINT nAction, UINT nParam, PVOID pParam, UINT nWinIni );
#define SystemParametersInfo SystemParametersInfoA
int     GetSystemMetrics( int nIndex );
HDC     GetDC( HWND h );
int     ReleaseDC( HWND h, HDC hdc );
HDC     CreateCompatibleDC( HDC hdc );
BOOL    DeleteDC( HDC hdc );
HGDIOBJ SelectObject( HDC hdc, HGDIOBJ h );
BOOL    DeleteObject( HGDIOBJ h );
HGDIOBJ GetStockObject( int n );
int     GetObjectA( HGDIOBJ h, int nBytes, LPVOID p );
#define GetObject GetObjectA
BOOL    GetIconInfo( HICON h, PICONINFO p );
int     GetDIBits( HDC hdc, HBITMAP h, UINT nStart, UINT nLines, LPVOID pBits, BITMAPINFO *pInfo, UINT nUsage );
HBITMAP CreateBitmap( int w, int h, UINT nPlanes, UINT nBits, const void *pBits );
HBITMAP CreateDIBSection( HDC hdc, const BITMAPINFO *pInfo, UINT nUsage, void **ppBits, HANDLE hSection, DWORD nOffset );
void    GlobalMemoryStatus( MEMORYSTATUS_PORT *p );
void    ExitProcess( UINT nCode );
#define SM_CXSCREEN		0
#define SM_CYSCREEN		1

// ---------------------------------------------------------------------------------------------
// Input plumbing used by port/pc_input.cpp. The POSIX platform layer feeds keyboard and mouse as
// window messages and answers GetAsyncKeyState; LoadLibraryA("xinput1_4.dll") returns a built-in
// module whose XInputGetState reads the platform's controllers (SDL / console pad API).
// ---------------------------------------------------------------------------------------------

SHORT   GetAsyncKeyState( int nKey );
SHORT   GetKeyState( int nKey );
BOOL    PtInRect( const RECT *pRect, POINT pt );
HMODULE LoadLibraryA( LPCSTR pszName );
HMODULE LoadLibraryExA( LPCSTR pszName, HANDLE hFile, DWORD nFlags );
#define LoadLibrary LoadLibraryA
FARPROC GetProcAddress( HMODULE h, LPCSTR pszName );
BOOL    FreeLibrary( HMODULE h );
HMODULE GetModuleHandleA( LPCSTR pszName );
#define GetModuleHandle GetModuleHandleA
UINT    GetSystemDirectoryA( LPSTR pszBuf, UINT nSize );
#define LOAD_LIBRARY_SEARCH_SYSTEM32	0x00000800
#define WHEEL_DELTA						120
#define WM_LBUTTONDBLCLK				0x0203
#define WM_RBUTTONDBLCLK				0x0206
#define WM_MBUTTONDOWN					0x0207
#define WM_MBUTTONUP					0x0208
#define VK_LBUTTON		0x01
#define VK_RBUTTON		0x02
#define VK_MBUTTON		0x04
#define VK_F1			0x70
#define VK_F2			0x71
#define VK_F3			0x72
#define VK_F4			0x73
#define VK_F5			0x74
#define VK_F10			0x79
#define VK_F11			0x7A
#define VK_F12			0x7B
#define VK_PRIOR		0x21
#define VK_NEXT			0x22
#define VK_END			0x23
#define VK_HOME			0x24
#define VK_INSERT		0x2D
#define VK_DELETE		0x2E
#define VK_LSHIFT		0xA0
#define VK_RSHIFT		0xA1
#define VK_LCONTROL		0xA2
#define VK_RCONTROL		0xA3
#define VK_LMENU		0xA4
#define VK_RMENU		0xA5
#define VK_OEM_3		0xC0

// Raw input: available when the platform backend supplies relative mouse motion (SDL2); the backend
// queues each packet (port_PosixPushRawMouse) and posts WM_INPUT with its handle. The headless
// backend has none: RegisterRawInputDevices fails and pc_input.cpp uses the keyboard to look around.
DECLARE_HANDLE(HRAWINPUT);
typedef struct tagRAWINPUTDEVICE { USHORT usUsagePage, usUsage; DWORD dwFlags; HWND hwndTarget; } RAWINPUTDEVICE, *PRAWINPUTDEVICE;
typedef struct tagRAWINPUTHEADER { DWORD dwType, dwSize; HANDLE hDevice; WPARAM wParam; } RAWINPUTHEADER;
typedef struct tagRAWMOUSE {
	USHORT usFlags; union { ULONG ulButtons; struct { USHORT usButtonFlags, usButtonData; }; };
	ULONG ulRawButtons; LONG lLastX, lLastY; ULONG ulExtraInformation;
} RAWMOUSE;
typedef struct tagRAWINPUT { RAWINPUTHEADER header; union { RAWMOUSE mouse; } data; } RAWINPUT;
BOOL    RegisterRawInputDevices( const RAWINPUTDEVICE *p, UINT n, UINT nSize );
UINT    GetRawInputData( HRAWINPUT h, UINT nCommand, LPVOID pData, UINT *pnSize, UINT nHeaderSize );
#define RIDEV_REMOVE					0x00000001
#define RIDEV_INPUTSINK					0x00000100
#define RID_INPUT						0x10000003
#define RIM_TYPEMOUSE					0
#define MOUSE_MOVE_RELATIVE				0
#define MOUSE_MOVE_ABSOLUTE				1
#define RI_MOUSE_LEFT_BUTTON_DOWN		0x0001
#define RI_MOUSE_LEFT_BUTTON_UP			0x0002
#define RI_MOUSE_RIGHT_BUTTON_DOWN		0x0004
#define RI_MOUSE_RIGHT_BUTTON_UP		0x0008
#define RI_MOUSE_WHEEL					0x0400

// Mutexes / thread control (fdx8padio.cpp)
HANDLE  CreateMutexA( LPSECURITY_ATTRIBUTES pAttr, BOOL bInitialOwner, LPCSTR pszName );
#define CreateMutex CreateMutexA
BOOL    ReleaseMutex( HANDLE h );
DWORD   ResumeThread( HANDLE h );
DWORD   SuspendThread( HANDLE h );
#define CREATE_SUSPENDED				0x00000004

#ifdef __cplusplus
}
#endif
