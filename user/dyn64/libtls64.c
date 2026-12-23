/* Faz 3.3: paylasimli TLS test kutuphanesi (PT_TLS + DTPMOD/DTPOFF). */
__thread int tls_var = 0x1234;
int tls_get(void) { return tls_var; }
void tls_set(int v) { tls_var = v; }
int tls_add(int a) { return tls_var + a; }
