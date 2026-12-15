/* Scheduler IDs and step declarations for test_om's single flash job. */
#define SCHED_GEN_SLOTS 1
enum { T_NET = 0 };
enum { S_FL_ERASE = 1, S_FL_PROG, S_FL_VERIFY, S_FL_DONE, S_COUNT };
uint8_t fl_erase(void);
uint8_t fl_prog(void);
uint8_t fl_verify(void);
uint8_t fl_done(void);
