/* Faz 3.3: R_X86_64_COPY test kutuphanesi. */
int copy_var = 0x5A5A;
int copy_arr[4] = { 1, 2, 3, 4 };
int copy_get(void) { return copy_var + copy_arr[2]; }
