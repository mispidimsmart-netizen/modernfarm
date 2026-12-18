import { useEffect, useState } from 'react';
import { RefreshCw, WifiOff } from 'lucide-react';
import { Button } from '@/components/ui/button';
import { clearReloadGuard } from '@/lib/lazyReload';

function currentLanguage(): 'bn' | 'en' {
  try {
    return window.localStorage.getItem('farmeye_language') === 'en' ? 'en' : 'bn';
  } catch {
    return 'bn';
  }
}

/**
 * Shown instead of a page whose code could not be downloaded (offline, or a
 * reload already failed). Retrying is always a user action — never automatic —
 * so the app cannot fall into a reload loop without a network.
 */
export function LazyLoadFallback({ offline }: { offline: boolean }) {
  const language = currentLanguage();
  const [online, setOnline] = useState(() => (typeof navigator === 'undefined' ? true : navigator.onLine));

  useEffect(() => {
    const up = () => setOnline(true);
    const down = () => setOnline(false);
    window.addEventListener('online', up);
    window.addEventListener('offline', down);
    return () => {
      window.removeEventListener('online', up);
      window.removeEventListener('offline', down);
    };
  }, []);

  const retry = () => {
    clearReloadGuard();
    window.location.reload();
  };

  const isOffline = offline && !online;

  return (
    <div className="flex min-h-[60vh] flex-col items-center justify-center gap-4 px-6 text-center">
      <div className="flex h-14 w-14 items-center justify-center rounded-2xl bg-muted text-muted-foreground">
        <WifiOff className="h-7 w-7" />
      </div>
      <div className="space-y-1">
        <h2 className="text-lg font-bold">
          {isOffline
            ? (language === 'bn' ? 'ইন্টারনেট সংযোগ নেই' : 'No internet connection')
            : (language === 'bn' ? 'পেজটি লোড করা যায়নি' : 'This page could not be loaded')}
        </h2>
        <p className="text-sm text-muted-foreground">
          {isOffline
            ? (language === 'bn'
                ? 'এই পেজটি খুলতে ইন্টারনেট লাগবে। সংযোগ ফিরে এলে আবার চেষ্টা করুন। নেট না থাকলেও খামারের বোর্ড নিজে থেকে চলতে থাকে।'
                : 'This page needs a connection to open. Try again once you are back online. Your farm controller keeps running on its own.')
            : (language === 'bn'
                ? 'সংযোগ ফিরে এসেছে — আবার চেষ্টা করুন।'
                : 'Please try again.')}
        </p>
      </div>
      <Button onClick={retry} disabled={isOffline} className="gap-2">
        <RefreshCw className="h-4 w-4" />
        {language === 'bn' ? 'আবার চেষ্টা করুন' : 'Try again'}
      </Button>
    </div>
  );
}
