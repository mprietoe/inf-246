//
// cowtest: pruebas de estres para Copy-on-Write fork().
//
// Sin COW, varias de estas pruebas fallan porque fork() intenta
// copiar mas memoria fisica de la que existe. Con COW deben pasar
// todas y terminar imprimiendo "ALL COW TESTS PASSED".
//

#include "kernel/types.h"
#include "kernel/memlayout.h"
#include "user/user.h"

// memoria fisica total disponible para el kernel y los procesos.
#define PHYS_SIZE ((uint64)(PHYSTOP - KERNBASE))
#define PGSZ 4096

// Reserva mas de la mitad de la memoria fisica y hace fork.
// Sin COW el hijo no cabe en memoria.
void
simpletest()
{
  uint64 sz = (PHYS_SIZE / 3) * 2;

  printf("simple: ");

  char *p = sbrk(sz);
  if (p == (char *)-1) {
    printf("sbrk(%ld) failed\n", sz);
    exit(-1);
  }

  for (char *q = p; q < p + sz; q += PGSZ)
    *(int *)q = getpid();

  int pid = fork();
  if (pid < 0) {
    printf("fork() failed\n");
    exit(-1);
  }

  if (pid == 0)
    exit(0);

  wait(0);

  if (sbrk(-sz) == (char *)-1) {
    printf("sbrk(-%ld) failed\n", sz);
    exit(-1);
  }

  printf("ok\n");
}

// Tres procesos escriben sobre las mismas paginas compartidas.
// Verifica que cada uno ve sus propios datos y que la memoria
// se libera correctamente (el test se repite varias veces).
void
threetest()
{
  uint64 sz = PHYS_SIZE / 4;
  int pid1, pid2;

  printf("three: ");

  char *p = sbrk(sz);
  if (p == (char *)-1) {
    printf("sbrk(%ld) failed\n", sz);
    exit(-1);
  }

  pid1 = fork();
  if (pid1 < 0) {
    printf("fork failed\n");
    exit(-1);
  }
  if (pid1 == 0) {
    pid2 = fork();
    if (pid2 < 0) {
      printf("fork failed");
      exit(-1);
    }
    if (pid2 == 0) {
      for (char *q = p; q < p + (sz / 5) * 4; q += PGSZ)
        *(int *)q = getpid();
      for (char *q = p; q < p + (sz / 5) * 4; q += PGSZ) {
        if (*(int *)q != getpid()) {
          printf("wrong content\n");
          exit(-1);
        }
      }
      exit(-1);
    }
    for (char *q = p; q < p + (sz / 2); q += PGSZ)
      *(int *)q = 9999;
    exit(0);
  }

  for (char *q = p; q < p + sz; q += PGSZ)
    *(int *)q = getpid();

  wait(0);

  pause(1);

  for (char *q = p; q < p + sz; q += PGSZ) {
    if (*(int *)q != getpid()) {
      printf("wrong content\n");
      exit(-1);
    }
  }

  if (sbrk(-sz) == (char *)-1) {
    printf("sbrk(-%ld) failed\n", sz);
    exit(-1);
  }

  printf("ok\n");
}

// El kernel escribe (copyout via read()) sobre una pagina COW.
char junk1[4096];
int fds[2];
char junk2[4096];
char buf[4096];
char junk3[4096];

void
filetest()
{
  printf("file: ");

  buf[0] = 99;

  for (int i = 0; i < 4; i++) {
    if (pipe(fds) != 0) {
      printf("pipe() failed\n");
      exit(-1);
    }
    int pid = fork();
    if (pid < 0) {
      printf("fork failed\n");
      exit(-1);
    }
    if (pid == 0) {
      pause(1);
      if (read(fds[0], buf, sizeof(i)) != sizeof(i)) {
        printf("error: read failed\n");
        exit(1);
      }
      pause(1);
      int j = *(int *)buf;
      if (j != i) {
        printf("error: read the wrong value\n");
        exit(1);
      }
      exit(0);
    }
    if (write(fds[1], &i, sizeof(i)) != sizeof(i)) {
      printf("error: write failed\n");
      exit(-1);
    }
  }

  int xstatus = 0;
  for (int i = 0; i < 4; i++) {
    wait(&xstatus);
    if (xstatus != 0) {
      exit(1);
    }
  }

  if (buf[0] != 99) {
    printf("error: child overwrote parent\n");
    exit(1);
  }

  printf("ok\n");
}

// Decenas de procesos comparten una region y escriben en ella de
// forma agresiva. Cada hijo valida que solo ve sus propias escrituras
// y el padre valida que su copia no fue alterada.
void
forkstress()
{
  uint64 sz = PHYS_SIZE / 8;
  int nproc = 30;

  printf("stress: ");

  char *p = sbrk(sz);
  if (p == (char *)-1) {
    printf("sbrk(%ld) failed\n", sz);
    exit(-1);
  }
  for (char *q = p; q < p + sz; q += PGSZ)
    *(int *)q = 12345;

  for (int i = 0; i < nproc; i++) {
    int pid = fork();
    if (pid < 0) {
      printf("fork failed\n");
      exit(-1);
    }
    if (pid == 0) {
      // solo lectura de toda la region: no debe copiar nada
      for (char *q = p; q < p + sz; q += PGSZ) {
        if (*(int *)q != 12345) {
          printf("child saw wrong content\n");
          exit(1);
        }
      }
      // escribe una parte distinta en cada hijo
      char *start = p + (i % 8) * (sz / 8);
      for (char *q = start; q < start + sz / 8; q += PGSZ)
        *(int *)q = getpid();
      for (char *q = start; q < start + sz / 8; q += PGSZ) {
        if (*(int *)q != getpid()) {
          printf("child wrong content\n");
          exit(1);
        }
      }
      exit(0);
    }
  }

  int xstatus;
  for (int i = 0; i < nproc; i++) {
    wait(&xstatus);
    if (xstatus != 0) {
      printf("child failed\n");
      exit(1);
    }
  }

  for (char *q = p; q < p + sz; q += PGSZ) {
    if (*(int *)q != 12345) {
      printf("parent content changed\n");
      exit(1);
    }
  }

  if (sbrk(-sz) == (char *)-1) {
    printf("sbrk(-%ld) failed\n", sz);
    exit(-1);
  }

  printf("ok\n");
}

int
main(int argc, char *argv[])
{
  simpletest();

  // repetir para comprobar que la memoria se libera bien.
  simpletest();

  threetest();
  threetest();
  threetest();

  filetest();

  forkstress();
  forkstress();

  printf("ALL COW TESTS PASSED\n");

  exit(0);
}
