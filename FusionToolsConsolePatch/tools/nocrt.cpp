// Only for the CRT-free clang-cl build (build_clang.sh). MSVC builds use the real CRT.
extern "C" {
#pragma function(memset)
void* memset(void* dst, int value, unsigned long long n) {
	auto* d = static_cast<volatile unsigned char*>(dst);
	for (unsigned long long i = 0; i < n; ++i) d[i] = static_cast<unsigned char>(value);
	return dst;
}
#pragma function(memcpy)
void* memcpy(void* dst, const void* src, unsigned long long n) {
	auto* d = static_cast<volatile unsigned char*>(dst);
	auto* s = static_cast<const unsigned char*>(src);
	for (unsigned long long i = 0; i < n; ++i) d[i] = s[i];
	return dst;
}
int _fltused = 0;
}
