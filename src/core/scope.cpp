#include "trace.h"
namespace shvi::trace {
static thread_local unsigned depth=0;
OursScope::OursScope(){++depth;}
OursScope::~OursScope(){--depth;}
bool Ours(){return depth>0;}
}
