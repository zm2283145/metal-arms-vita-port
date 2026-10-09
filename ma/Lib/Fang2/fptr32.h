//////////////////////////////////////////////////////////////////////////////////////
// fptr32.h - 4-byte pointer member type for structures read directly from data files.
//
// Console-port branch. Many Fang/game structures are loaded straight from disk and then
// "pointerized" in place: their pointer members hold 32-bit offsets in the file and are
// overwritten with addresses. On 32-bit targets (Win32, PS Vita) a plain T* fits that slot.
// On 64-bit targets (the x64 test build, PS5) the game keeps every pointer below 4 GB
// (docs/console-port-plan.md, strategy A), so the address still fits in 32 bits; FPtr32<T>
// stores it in a u32 so the in-memory layout matches the file.
//
//   FPtr32<GraphVert> m_paVerts;   // was: GraphVert *m_paVerts;
//
// On 32-bit builds FPtr32<T> is exactly T*, so nothing changes there.
//////////////////////////////////////////////////////////////////////////////////////
#ifndef _FPTR32_H_
#define _FPTR32_H_ 1

#include <stddef.h>	// size_t (pointer-sized on every target we build); no <stdint.h>: amx.h has its own int32_t

#if defined(_WIN64) || defined(__x86_64__) || defined(__aarch64__) || defined(__LP64__)

	template< class T >
	class FPtr32 {
	public:
		FPtr32() = default;										// trivial: lives inside file images and unions
		FPtr32( T *p ) { Set( p ); }
		FPtr32 &operator=( T *p ) { Set( p ); return *this; }

		operator T *() const { return (T *)(size_t)m_nAddress; }
		T *operator->() const { return (T *)(size_t)m_nAddress; }
		T *Get( void ) const { return (T *)(size_t)m_nAddress; }

		// Raw 32-bit slot (the file offset before pointerization).
		unsigned int &Raw( void ) { return m_nAddress; }
		unsigned int Raw( void ) const { return m_nAddress; }

	private:
		void Set( T *p ) {
			const size_t n = (size_t)p;
			if( n >> 32 ) {
				// Strategy A guarantees every game address is below 4 GB; a high pointer here
				// means memory came from outside the low arena.
				extern void fptr32_ReportHighPointer( const void *p );
				fptr32_ReportHighPointer( p );
			}
			m_nAddress = (unsigned int)n;
		}
		unsigned int m_nAddress;
	};

	static_assert( sizeof(FPtr32<void>) == 4, "FPtr32 must be 4 bytes" );

#else

	template< class T > using FPtr32 = T *;

#endif

#endif
