#pragma once
#include "Base.h"
#include "ThreadManager.h"
#include "JobGroup.h"

// std
#include <algorithm>



namespace KTN
{
    /**
    * @brief Helper static class that provides iteration and reduction over one-dimensional ranges.
    * 
    * @param LoopFn   void LoopFn(size_t p_Begin, size_t p_End);
    * @param ReduceFn void ReduceFn(T& p_Result, size_t p_Begin, size_t p_End);
    * @param JoinFn   void JoinFn(T& p_Result, T&& p_Other);
    **/
    class KTN_API Execute
    {
        public:
            template <typename LoopFn>
            _ALWAYS_INLINE_ static void ForEach(size_t p_Begin, size_t p_End, const LoopFn& p_Loop, size_t p_Threshold = 1024)
            {
                KTN_PROFILE_FUNCTION();

                if (p_End - p_Begin < p_Threshold)
                    return p_Loop(p_Begin, p_End);

                const size_t chunkSize = std::max((size_t)1, size_t((p_End - p_Begin) / ThreadManager::Get().GetNumThreads()));

                auto group             = JobGroup::Create();
                for (size_t i = p_Begin; i < p_End; i += chunkSize)
                {
                    const size_t next  = std::min(p_End, i + chunkSize);
                    ThreadManager::Get().ScheduleJob(group, [=]() { p_Loop(i, next); });
                }
                group->Wait();
            }

            template <typename T, typename ReduceFn, typename JoinFn>
            _ALWAYS_INLINE_ static T Reduce(size_t p_Begin, size_t p_End, const T& p_Init, const ReduceFn& p_Reduce, const JoinFn& p_Join, size_t p_Threshold = 1024)
            {
                KTN_PROFILE_FUNCTION();

                if (p_End - p_Begin < p_Threshold)
                {
                    T result(p_Init);
                    p_Reduce(result, p_Begin, p_End);
                    return result;
                }

                const size_t threadCount = ThreadManager::Get().GetNumThreads();
                const size_t chunkSize   = std::max((size_t)1, size_t((p_End - p_Begin) / threadCount));
                std::vector<T> perThreadResults(threadCount, p_Init);

                auto group               = JobGroup::Create();
                for (size_t i = p_Begin; i < p_End; i += chunkSize)
                {
                    const size_t next    = std::min(p_End, i + chunkSize);

                    ThreadManager::Get().ScheduleJob(group, [&, i, next]()
                    {
                        auto threadIndex = ThreadManager::GetCurrentThreadIndex();
                        auto& result     = perThreadResults[threadIndex];
                        p_Reduce(result, i, next);
                    });
                }
                group->Wait();

                for (size_t i = 1; i < threadCount; ++i)
                    p_Join(perThreadResults[0], std::move(perThreadResults[i]));

                return perThreadResults[0];
            }
    };

} // namespace KTN