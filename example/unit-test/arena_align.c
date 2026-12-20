#define ARENA_IMPLEMENTATION
#include <arena.h>

// arena_alloc must return a pointer aligned for every type, i.e. at least
// _Alignof(max_align_t). Accessing an object through a pointer that does not
// satisfy the object's alignment is undefined behavior, which UBSan
// (enabled for .c unit tests by nob.c) diagnoses.
int main(void)
{
  struct max_aligned {
    _Alignas(max_align_t) unsigned char bytes[sizeof(max_align_t)];
  };

  struct max_aligned *ptr = arena_alloc(sizeof *ptr);
  ptr->bytes[0] = 1;

  return 0;
}
