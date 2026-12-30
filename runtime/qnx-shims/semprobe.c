/* semprobe: which semaphore object does each open form resolve to?
 * Opens the named sem WITHOUT O_CREAT (as the devuser app does), then
 * sem_trywaits for a few seconds, printing every post it sees.
 * usage: semprobe <name> [seconds] */
#include <semaphore.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>

int main(int argc, char** argv) {
  const char* name = argc > 1 ? argv[1] : "/q20frame_rdy";
  int secs = argc > 2 ? atoi(argv[2]) : 6;
  sem_t* s = sem_open(name, 0);
  if (s == SEM_FAILED) {
    printf("sem_open %s failed errno=%d (%s)\n", name, errno, strerror(errno));
    return 1;
  }
  printf("sem_open %s ok %p; trywaiting %ds\n", name, (void*)s, secs);
  fflush(stdout);
  time_t end = time(NULL) + secs;
  int n = 0;
  while (time(NULL) < end) {
    if (sem_trywait(s) == 0) {
      n++;
      printf("got a post (%d)\n", n);
      fflush(stdout);
    }
    usleep(20000);
  }
  printf("total %d posts in %ds\n", n, secs);
  return 0;
}
