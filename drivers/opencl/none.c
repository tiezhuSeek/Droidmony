// The OpenCL that is not there. HarmonyOS' libOpenCL.so hands every call to libOpenCL_impl.so, the GPU's own, and ends the process if that is missing: video_processing_service ended again and again whenever pictures or video were shown.
// This one says that there is no platform, which its callers know how to live with; nothing else here is ever reached.
#define API __attribute__((visibility("default")))
API int clGetPlatformIDs(unsigned n,void**p,unsigned*count){ if(count)*count=0; return -1001; } // CL_PLATFORM_NOT_FOUND_KHR
API int clGetDeviceIDs(void*p,unsigned long type,unsigned n,void**d,unsigned*count){ if(count)*count=0; return -1; } // CL_DEVICE_NOT_FOUND
API void*clGetExtensionFunctionAddress(const char*n){ return 0; }
#define N(f) API int cl##f(void){ return -59; } // CL_INVALID_OPERATION
#define P(f) API void*cl##f(void){ return 0; }
N(GetPlatformInfo) N(GetDeviceInfo) N(CreateSubDevices) N(RetainDevice) N(ReleaseDevice) N(SetDefaultDeviceCommandQueue) N(GetDeviceAndHostTimer) N(GetHostTimer) N(RetainContext) N(ReleaseContext) N(GetContextInfo)
N(SetContextDestructorCallback) N(RetainCommandQueue) N(ReleaseCommandQueue) N(GetCommandQueueInfo) N(RetainMemObject) N(ReleaseMemObject) N(GetSupportedImageFormats) N(GetMemObjectInfo) N(GetImageInfo) N(GetPipeInfo)
N(SetMemObjectDestructorCallback) N(RetainSampler) N(ReleaseSampler) N(GetSamplerInfo) N(RetainProgram) N(ReleaseProgram) N(SetProgramReleaseCallback) N(SetProgramSpecializationConstant) N(BuildProgram) N(CompileProgram)
N(UnloadPlatformCompiler) N(UnloadCompiler) N(GetProgramInfo) N(GetProgramBuildInfo) N(CreateKernelsInProgram) N(RetainKernel) N(ReleaseKernel) N(SetKernelArg) N(SetKernelArgSVMPointer) N(SetKernelExecInfo) N(GetKernelInfo)
N(GetKernelArgInfo) N(GetKernelWorkGroupInfo) N(GetKernelSubGroupInfo) N(WaitForEvents) N(GetEventInfo) N(RetainEvent) N(ReleaseEvent) N(SetUserEventStatus) N(SetEventCallback) N(GetEventProfilingInfo) N(Flush) N(Finish)
N(EnqueueReadBuffer) N(EnqueueReadBufferRect) N(EnqueueWriteBuffer) N(EnqueueWriteBufferRect) N(EnqueueFillBuffer) N(EnqueueCopyBuffer) N(EnqueueCopyBufferRect) N(EnqueueReadImage) N(EnqueueWriteImage) N(EnqueueFillImage)
N(EnqueueCopyImage) N(EnqueueCopyImageToBuffer) N(EnqueueCopyBufferToImage) N(EnqueueUnmapMemObject) N(EnqueueMigrateMemObjects) N(EnqueueNDRangeKernel) N(EnqueueNativeKernel) N(EnqueueTask) N(EnqueueMarkerWithWaitList)
N(EnqueueBarrierWithWaitList) N(EnqueueMarker) N(EnqueueBarrier) N(EnqueueWaitForEvents) N(EnqueueSVMFree) N(EnqueueSVMMemcpy) N(EnqueueSVMMemFill) N(EnqueueSVMMap) N(EnqueueSVMUnmap) N(EnqueueSVMMigrateMem) N(GetGLObjectInfo)
N(GetGLTextureInfo) N(EnqueueAcquireGLObjects) N(EnqueueReleaseGLObjects) N(GetGLContextInfoKHR)
P(CreateContext) P(CreateContextFromType) P(CreateCommandQueueWithProperties) P(CreateCommandQueue) P(CreateBuffer) P(CreateBufferWithProperties) P(CreateSubBuffer) P(CreateImage) P(CreateImageWithProperties) P(CreateImage2D)
P(CreateImage3D) P(CreatePipe) P(SVMAlloc) P(CreateSamplerWithProperties) P(CreateSampler) P(CreateProgramWithSource) P(CreateProgramWithBinary) P(CreateProgramWithBuiltInKernels) P(CreateProgramWithIL) P(LinkProgram)
P(CreateKernel) P(CloneKernel) P(CreateUserEvent) P(EnqueueMapBuffer) P(EnqueueMapImage) P(GetExtensionFunctionAddressForPlatform) P(CreateFromGLBuffer) P(CreateFromGLTexture) P(CreateFromGLTexture2D) P(CreateFromGLTexture3D)
P(CreateFromGLRenderbuffer) P(CreateEventFromGLsyncKHR) P(ImportMemoryARM)
