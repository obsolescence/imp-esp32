/* scpt.h — the esp32-imp mini-SCP (the boot-script interpreter). */
#ifndef SCPT_H
#define SCPT_H

void scpt_init (void);
void scpt_boot (void);                  /* run flash file boot.simh */
void scpt_prompt_loop (void);           /* the imp> prompt */
void scpt_exec_line (char *line);       /* one command line, in place */
int  scpt_status_text (char *buf, int len);  /* the zoo's H316_STATUS text */

#endif
