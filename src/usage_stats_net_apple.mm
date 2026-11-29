// Anonymous usage stats and the report box: the macOS sender (NSURLSession, Foundation; already loaded by SDL).
// Ephemeral session: no cookies, no cache, no stored credentials; fixed User-Agent and Accept-Language, so the request
// says nothing about the Mac or its language. A delegate refuses every redirect (a 3xx comes back as its own status:
// the body never goes anywhere the caller did not name), keeps at most 16 KB of the answer while it arrives (more:
// the request fails), and the whole request is cut off at timeoutMs + 500 ms or when *cancel becomes true.
// TLS: the system's normal certificate checks (no override). The body is HTTPBody, so a Content-Length is sent.
#import <Foundation/Foundation.h>

#include "usage_stats.h"

#include <algorithm>

static const NSUInteger kReplyCap = 16384;

@interface UASendDelegate : NSObject <NSURLSessionDataDelegate>
{
@public
    int status;          // the HTTP status (any, a 3xx included), 0 = none yet
    long retryAfter;     // its Retry-After header in seconds, -1 = none
    BOOL failed;         // transport error, cut short, or a reply over the cap
    BOOL timedOut;
    NSMutableData *data;
    dispatch_semaphore_t done;
}
@end

@implementation UASendDelegate
- (void)dealloc
{
    // late callbacks of a cut task may still run until the session lets the delegate go: its own data lives here
    [data release];
#if !__has_feature(objc_arc)
    if ( done )
        dispatch_release(done);
#endif
    [super dealloc];
}
- (void)URLSession:(NSURLSession *)session
                          task:(NSURLSessionTask *)task
    willPerformHTTPRedirection:(NSHTTPURLResponse *)response
                    newRequest:(NSURLRequest *)request
             completionHandler:(void (^)(NSURLRequest *))completionHandler
{
    (void)session; (void)task; (void)response; (void)request;
    completionHandler(nil); // never follow: the 3xx itself is the answer
}
- (void)URLSession:(NSURLSession *)session
              dataTask:(NSURLSessionDataTask *)dataTask
    didReceiveResponse:(NSURLResponse *)response
     completionHandler:(void (^)(NSURLSessionResponseDisposition))completionHandler
{
    (void)session; (void)dataTask;
    if ( [response isKindOfClass:[NSHTTPURLResponse class]] )
    {
        NSHTTPURLResponse *h = (NSHTTPURLResponse *)response;
        status = (int)h.statusCode;
        NSString *ra = [h valueForHTTPHeaderField:@"Retry-After"];
        retryAfter = ra ? UsageStats::RetryAfterSeconds(ra.UTF8String ? ra.UTF8String : "") : -1;
    }
    completionHandler(NSURLSessionResponseAllow);
}
- (void)URLSession:(NSURLSession *)session dataTask:(NSURLSessionDataTask *)dataTask didReceiveData:(NSData *)d
{
    (void)session;
    if ( data.length + d.length > kReplyCap )
    {
        failed = YES; // a reply this large is not the board's: stop downloading it
        [dataTask cancel];
        return;
    }
    [data appendData:d];
}
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task didCompleteWithError:(NSError *)error
{
    (void)session; (void)task;
    if ( error )
    {
        failed = YES;
        if ( error.code == NSURLErrorTimedOut )
            timedOut = YES;
    }
    dispatch_semaphore_signal(done);
}
@end

namespace UsageStats
{

int DefaultSend(const std::string &url, const std::string &body, int timeoutMs)
{
    return DefaultSendEx(url, body, timeoutMs, nullptr, nullptr);
}

int DefaultSendEx(const std::string &url, const std::string &body, int timeoutMs, std::string *resp,
                  const std::atomic<bool> *cancel, long *retryAfter)
{
    if ( resp )
        resp->clear();
    if ( retryAfter )
        *retryAfter = -1;
    int result = -1;
    @autoreleasepool
    {
        NSURL *u = [NSURL URLWithString:[NSString stringWithUTF8String:url.c_str()]];
        if ( !u )
            return -1;
        NSURLSessionConfiguration *cfg = [NSURLSessionConfiguration ephemeralSessionConfiguration];
        cfg.timeoutIntervalForRequest = timeoutMs / 1000.0;
        cfg.timeoutIntervalForResource = timeoutMs / 1000.0;
        cfg.HTTPCookieStorage = nil;
        cfg.HTTPShouldSetCookies = NO;
        cfg.URLCache = nil;
        cfg.URLCredentialStorage = nil;
        cfg.HTTPAdditionalHeaders = @{@"User-Agent" : @"UA-Reforged", @"Accept-Language" : @"en"};
        UASendDelegate *del = [[UASendDelegate alloc] init];
        del->data = [[NSMutableData alloc] init];
        del->done = dispatch_semaphore_create(0);
        del->retryAfter = -1;
        NSOperationQueue *q = [[NSOperationQueue alloc] init];
        q.maxConcurrentOperationCount = 1; // the delegate's calls one after another
        NSURLSession *session = [NSURLSession sessionWithConfiguration:cfg delegate:del delegateQueue:q];
        NSMutableURLRequest *req = [NSMutableURLRequest requestWithURL:u];
        req.HTTPMethod = @"POST";
        [req setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
        [req setValue:@"UA-Reforged" forHTTPHeaderField:@"User-Agent"];
        req.HTTPBody = [NSData dataWithBytes:body.data() length:body.size()];
        NSURLSessionDataTask *task = [session dataTaskWithRequest:req];
        [task resume];

        // wait in short slices: the deadline and a cancel are seen within 50 ms
        const int64_t limitMs = (int64_t)timeoutMs + 500;
        int64_t waited = 0;
        bool finished = false, cut = false;
        while ( !finished )
        {
            if ( dispatch_semaphore_wait(del->done, dispatch_time(DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC)) == 0 )
                finished = true;
            else if ( (cancel && cancel->load()) || (waited += 50) >= limitMs )
            {
                cut = true;
                break;
            }
        }
        if ( cut )
        {
            [task cancel];
            result = (cancel && cancel->load()) ? -3 : -2;
        }
        else if ( del->failed )
            result = del->timedOut ? -2 : -1; // cut short, over the cap, or no connection: never a partial "success"
        else
        {
            result = del->status > 0 ? del->status : -1;
            if ( retryAfter )
                *retryAfter = del->retryAfter;
            if ( resp && del->data.length )
                resp->assign((const char *)del->data.bytes, std::min<size_t>(del->data.length, kReplyCap));
        }
        // the session holds the delegate until it is invalidated; a cut task's late callbacks only touch the
        // delegate, which lives until then
        [session invalidateAndCancel];
        [q release];
        [del release]; // the session keeps it until invalidation has finished
    }
    return result;
}

// "Your reports" status lookups (GET) go through the curl child (src/usage_stats_platform.cpp), not NSURLSession: it
// sends a GET again by itself, at once, when the connection closes without an answer (measured: 3 requests for one
// lookup), and that cannot be turned off. curl sends exactly one.
int DefaultGetEx(const std::string &url, int timeoutMs, std::string *resp, const std::atomic<bool> *cancel, long *retryAfter)
{
    return CurlGet(url, timeoutMs, resp, cancel, retryAfter);
}

} // namespace UsageStats
