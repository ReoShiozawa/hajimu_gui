// macOS のローカル再生。ゲーム側の入力ループを止めず、外部コマンドを経由しない。
#import <Cocoa/Cocoa.h>
#import <AVFoundation/AVFoundation.h>
#import <QuartzCore/QuartzCore.h>

static AVSpeechSynthesizer *voice;
static AVPlayer *player;
static NSWindow *overlay;
static id endObserver;
static CFTimeInterval lastUpdate;
static double lastPosition;
static bool ended;

bool hjp_speak(const char *text, float volume) {
    if (![NSThread isMainThread] || !text) return false;
    @autoreleasepool {
        [voice stopSpeakingAtBoundary:AVSpeechBoundaryImmediate];
        if (!*text) { voice = nil; return true; }
        NSString *message = [NSString stringWithUTF8String:text];
        if (!message || message.length > 32000) return false;
        if (!voice) voice = [AVSpeechSynthesizer new];
        AVSpeechUtterance *line = [AVSpeechUtterance speechUtteranceWithString:message];
        line.voice = [AVSpeechSynthesisVoice voiceWithLanguage:@"ja-JP"];
        line.volume = volume;
        [voice speakUtterance:line];
        return voice != nil;
    }
}

void hjp_movie_stop(void) {
    if (![NSThread isMainThread]) return;
    if (endObserver) [[NSNotificationCenter defaultCenter] removeObserver:endObserver];
    endObserver = nil;
    [player pause];
    [overlay.parentWindow removeChildWindow:overlay];
    [overlay orderOut:nil];
    overlay = nil;
    player = nil;
}

bool hjp_movie_start(const char *path, float volume) {
    if (![NSThread isMainThread] || !path || !*path) return false;
    @autoreleasepool {
        NSWindow *parent = NSApp.keyWindow ?: NSApp.mainWindow;
        NSString *file = [NSString stringWithUTF8String:path];
        if (!parent || !file || ![@[@"mp4", @"mov", @"m4v"] containsObject:file.pathExtension.lowercaseString]
            || ![[NSFileManager defaultManager] isReadableFileAtPath:file]) return false;
        hjp_movie_stop();
        AVPlayerItem *item = [AVPlayerItem playerItemWithURL:[NSURL fileURLWithPath:file]];
        player = [AVPlayer playerWithPlayerItem:item];
        player.volume = volume;
        NSRect rect = [parent convertRectToScreen:parent.contentView.bounds];
        overlay = [[NSWindow alloc] initWithContentRect:rect styleMask:NSWindowStyleMaskBorderless
                                               backing:NSBackingStoreBuffered defer:NO];
        overlay.releasedWhenClosed = NO;
        overlay.ignoresMouseEvents = YES;
        overlay.backgroundColor = NSColor.blackColor;
        overlay.contentView.layer = [AVPlayerLayer playerLayerWithPlayer:player];
        overlay.contentView.wantsLayer = YES;
        [parent addChildWindow:overlay ordered:NSWindowAbove];
        ended = false;
        endObserver = [[NSNotificationCenter defaultCenter]
            addObserverForName:AVPlayerItemDidPlayToEndTimeNotification object:item
            queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) {
                if (n.object == player.currentItem) ended = true;
            }];
        lastUpdate = CACurrentMediaTime();
        lastPosition = -1;
        [player play];
        return true;
    }
}

// 終端・失敗ともに資源を解放。壊れた動画で呼出側が永久待ちしないようにする。
int hjp_movie_state(void) {
    if (![NSThread isMainThread]) return -1;
    if (!player) return 0;
    @autoreleasepool {
        NSWindow *parent = overlay.parentWindow;
        double pos = CMTimeGetSeconds(player.currentTime);
        if (isfinite(pos) && pos > lastPosition) {
            lastUpdate = CACurrentMediaTime();
            lastPosition = pos;
        }
        if (ended || !parent || player.currentItem.status == AVPlayerItemStatusFailed ||
            player.status == AVPlayerStatusFailed || CACurrentMediaTime() - lastUpdate > 15) {
            int status = ended ? 0 : -1;
            hjp_movie_stop();
            return status;
        }
        NSRect rect = [parent convertRectToScreen:parent.contentView.bounds];
        if (!NSEqualRects(rect, overlay.frame)) [overlay setFrame:rect display:YES];
        return 1;
    }
}
