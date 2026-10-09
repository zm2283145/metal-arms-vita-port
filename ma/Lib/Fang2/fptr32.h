//////////////////////////////////////////////////////////////////////////////////////
// fptr32.h - 4-byte pointer member type for structures read directly from data files.
//
// Console-port branch. Many Fang/game structures are loaded straight from disk and then
// "pointerized" in place: their pointer members hold 32-bit offsets in the file and are
// overwritten with addresses. On 32-bit targets (Win32, PS Vita) a plain T* fits that slot.
// On 64-bit targets (the x64 test build, PS5) the game keeps every pointer below 4 GB
// (docs/console-port-plan.md, strategy A), so the address still fits in 32 bits; FPtr32<T>
// stores it in 32 bits so the in-memory layout matches the file.
//
//   FPtr32<GraphVert> m_paVerts;   // was: GraphVert *m_paVerts;
//
// It converts implicitly to T* (indexing, ->, comparisons, if( p ), passing to functions)
// and explicitly to other pointer types and to integers, so the engine's existing
// "(u32)pPtr + nBase" style fixups keep compiling. On 32-bit builds FPtr32<T> is exactly T*.
//////////////////////////////////////////////////////////////////////////////////////
#ifndef _FPTR32_H_
#define _FPTR32_H_ 1

#include <stddef.h>	// size_t (pointer-sized on every target we build); no <stdint.h>: amx.h has its own int32_t

#if defined(_WIN64) || defined(__x86_64__) || defined(__aarch64__) || defined(__LP64__)

	extern void fptr32_ReportHighPointer( const void *p );

	template< class T >
	class FPtr32 {
	public:
		FPtr32() = default;										// trivial: lives inside file images and unions
		FPtr32( T *p ) { Set( p ); }
		FPtr32 &operator=( T *p ) { Set( p ); return *this; }

		operator T *() const { return (T *)(size_t)m_nAddress; }
		T *operator->() const { return (T *)(size_t)m_nAddress; }
		T *Get( void ) const { return (T *)(size_t)m_nAddress; }

		// Explicit casts used by the engine's offset/pointer fixup code.
		template< class U > explicit operator U *() const { return (U *)(size_t)m_nAddress; }
		explicit operator unsigned int() const { return m_nAddress; }
		explicit operator int() const { return (int)m_nAddress; }
		explicit operator unsigned long() const { return m_nAddress; }
		explicit operator long() const { return (long)m_nAddress; }
		explicit operator unsigned long long() const { return m_nAddress; }
		explicit operator long long() const { return (long long)m_nAddress; }

		// Pointer arithmetic in place (e.g. walking a string table: pszValue += nLen).
		FPtr32 &operator+=( ptrdiff_t n ) { Set( Get() + n ); return *this; }
		FPtr32 &operator-=( ptrdiff_t n ) { Set( Get() - n ); return *this; }

		// Raw 32-bit slot (the file offset before pointerization).
		unsigned int &Raw( void ) { return m_nAddress; }
		unsigned int Raw( void ) const { return m_nAddress; }

	private:
		void Set( T *p ) {
			const size_t n = (size_t)p;
			if( n >> 32 ) {
				// Strategy A guarantees every game address is below 4 GB; a high pointer here
				// means memory came from outside the low arena.
				fptr32_ReportHighPointer( p );
			}
			m_nAddress = (unsigned int)n;
		}
		unsigned int m_nAddress;
	};

	static_assert( sizeof(FPtr32<void>) == 4, "FPtr32 must be 4 bytes" );

	// Endian swap of the 4-byte slot (ChangeEndian() helpers). Preferred over
	// fang_ConvertEndian( void * ), which would swap 8 bytes.
	template< class T >
	inline FPtr32<T> fang_ConvertEndian( FPtr32<T> p ) {
		unsigned int n = p.Raw();
		p.Raw() = ( n >> 24 ) | ( ( n >> 8 ) & 0xff00u ) | ( ( n << 8 ) & 0xff0000u ) | ( n << 24 );
		return p;
	}

#else

	template< class T > using FPtr32 = T *;

#endif

#endif
