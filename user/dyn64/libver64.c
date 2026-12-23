/* Faz 3.3: sembol versiyonlama test kutuphanesi (VER_1 / VER_2). */
int ver_impl_v1(void) { return 1; }
int ver_impl_v2(void) { return 2; }
__asm__(".symver ver_impl_v1,ver_api@VER_1");
__asm__(".symver ver_impl_v2,ver_api@@VER_2");
