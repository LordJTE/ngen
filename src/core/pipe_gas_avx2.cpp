#define MANY 8
#include "pipe_gas.inl"

namespace live {

void PipeGas::sums_8(const Lists &gas, bool flow) {
	flow ? Work<Many>::flow(gas) : Work<Many>::settle(gas);
}

} // namespace live
