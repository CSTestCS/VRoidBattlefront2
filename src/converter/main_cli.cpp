// Command-line build of the converter, used for development and tests only.
#include "builder.h"
int main(int c, char** v) {
   if (c < 2) return 2;
   try { auto r = buildAll(v[1], c > 2, [](float, const std::string&) {}); printf("avatars %d units %d problems %d uptodate %d\n", r.avatars, r.units, r.problems, int(r.upToDate)); return 0; }
   catch (std::exception& e) { printf("error: %s\n", e.what()); return 1; }
}
