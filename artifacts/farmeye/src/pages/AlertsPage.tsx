import { useState, useCallback, useMemo, useEffect } from 'react';
import { useSearchParams } from 'react-router-dom';
import { motion, AnimatePresence } from 'framer-motion';
import { Bell, CheckCircle, History, ShieldCheck, Eye, AlertCircle, Moon, Send } from 'lucide-react';
import { toast } from 'sonner';
import { useAuth } from '@/context/AuthContext';
import { useAcknowledgeAlert } from '@/hooks/useFarmData';
import { useSmartAlerts } from '@/hooks/useSmartAlerts';
import { translations } from '@/lib/translations';
import { Header } from '@/components/Header';
import { BottomNav } from '@/components/BottomNav';
import { IndustrialAlertCard } from '@/components/alerts/IndustrialAlertCard';
import { AlertTimeline } from '@/components/alerts/AlertTimeline';
import { AlertDeliveryHistoryTab } from '@/components/alerts/AlertDeliveryHistoryTab';
import { Tabs, TabsContent, TabsList, TabsTrigger } from '@/components/ui/tabs';
import type { SmartAlert } from '@/hooks/useSmartAlerts';

// Group alerts into priority categories
function groupByPriority(alerts: SmartAlert[]) {
  const critical: SmartAlert[] = [];
  const attention: SmartAlert[] = [];
  const safeInfo: SmartAlert[] = [];

  alerts.forEach(alert => {
    if (alert.level === 'danger') {
      critical.push(alert);
    } else if (alert.level === 'warning') {
      attention.push(alert);
    } else {
      safeInfo.push(alert);
    }
  });

  return { critical, attention, safeInfo };
}

export function AlertsPage() {
  const { language } = useAuth();
  const { activeAlerts, resolvedAlerts, isQuietHours } = useSmartAlerts();
  const acknowledgeAlert = useAcknowledgeAlert();
  const [searchParams, setSearchParams] = useSearchParams();

  // Handle ?ack=<id> from push notification action
  useEffect(() => {
    const ackId = searchParams.get('ack');
    if (!ackId) return;
    acknowledgeAlert.mutate(ackId, {
      onSuccess: () => toast.success(language === 'bn' ? 'সতর্কতা স্বীকৃত' : 'Alert acknowledged'),
      onError: (e: any) =>
        toast.error(language === 'bn' ? 'স্বীকৃতি ব্যর্থ' : 'Acknowledge failed', { description: e?.message }),
    });
    const next = new URLSearchParams(searchParams);
    next.delete('ack');
    setSearchParams(next, { replace: true });
    // eslint-disable-next-line react-hooks/exhaustive-deps
  }, []);

  // Locally dismissed synthetic alerts
  const [localDismissed, setLocalDismissed] = useState<Set<string>>(new Set());

  const handleAcknowledge = useCallback((id: string) => {
    if (id.startsWith('synthetic_')) {
      setLocalDismissed(prev => {
        const next = new Set(prev);
        next.add(id);
        return next;
      });
      return;
    }
    if (id.startsWith('group_')) {
      const grouped = activeAlerts.find(a => a.id === id);
      const childIds = (grouped?.childAlerts ?? [])
        .map(c => c.id)
        .filter(cid => !cid.startsWith('synthetic_') && !cid.startsWith('group_'));
      childIds.forEach(cid => acknowledgeAlert.mutate(cid));
      setLocalDismissed(prev => {
        const next = new Set(prev);
        next.add(id);
        return next;
      });
      return;
    }
    acknowledgeAlert.mutate(id);
  }, [acknowledgeAlert, activeAlerts]);

  const visibleActiveAlerts = useMemo(
    () => activeAlerts.filter(a => !localDismissed.has(a.id)),
    [activeAlerts, localDismissed]
  );

  const { critical, attention, safeInfo } = groupByPriority(visibleActiveAlerts);
  const visibleCounts = {
    danger: critical.length,
    warning: attention.length,
    info: safeInfo.length,
    total: visibleActiveAlerts.length,
  };

  return (
    <div className="min-h-screen bg-background">
      <Header />

      <main className="page-container px-4">
        <motion.div
          initial={{ opacity: 0, y: 10 }}
          animate={{ opacity: 1, y: 0 }}
        >
          {/* Header */}
          <div className="mb-4 flex items-center justify-between">
            <h2 className="section-title">{translations.alerts.title[language]}</h2>
            
            {visibleCounts.total > 0 && (
              <div className="flex items-center gap-2">
                {visibleCounts.danger > 0 && (
                  <span className="flex items-center gap-1 rounded-full bg-red-100 dark:bg-red-900/30 px-2 py-1 text-xs font-medium text-red-700 dark:text-red-300">
                    <AlertCircle size={12} />
                    {visibleCounts.danger}
                  </span>
                )}
                {visibleCounts.warning > 0 && (
                  <span className="flex items-center gap-1 rounded-full bg-amber-100 dark:bg-amber-900/30 px-2 py-1 text-xs font-medium text-amber-700 dark:text-amber-300">
                    <Eye size={12} />
                    {visibleCounts.warning}
                  </span>
                )}
                {visibleCounts.info > 0 && (
                  <span className="flex items-center gap-1 rounded-full bg-blue-100 dark:bg-blue-900/30 px-2 py-1 text-xs font-medium text-blue-700 dark:text-blue-300">
                    <ShieldCheck size={12} />
                    {visibleCounts.info}
                  </span>
                )}
              </div>
            )}
          </div>

          {/* Quiet hours */}
          {isQuietHours && (
            <div className="mb-4 flex items-center gap-2 rounded-lg bg-muted/50 p-3 text-sm text-muted-foreground">
              <Moon size={16} />
              <span>
                {language === 'bn' 
                  ? 'রাতের শান্ত মোড চালু — শুধু জরুরি বিষয়ে শব্দ হবে' 
                  : 'Quiet hours active — only critical alerts will sound'}
              </span>
            </div>
          )}

          <Tabs defaultValue="active" className="w-full">
            <TabsList className="mb-4 grid w-full grid-cols-3">
              <TabsTrigger value="active" className="flex items-center gap-2">
                <Bell size={16} />
                {language === 'bn' ? 'নতুন' : 'Active'}
                {visibleCounts.total > 0 && (
                  <span className="ml-1 rounded-full bg-destructive px-1.5 py-0.5 text-xs text-destructive-foreground">
                    {visibleCounts.total}
                  </span>
                )}
              </TabsTrigger>
              <TabsTrigger value="history" className="flex items-center gap-2">
                <History size={16} />
                {language === 'bn' ? 'ইতিহাস' : 'History'}
              </TabsTrigger>
              <TabsTrigger value="delivery" className="flex items-center gap-2">
                <Send size={16} />
                {language === 'bn' ? 'ডেলিভারি' : 'Delivery'}
              </TabsTrigger>
            </TabsList>

            <TabsContent value="active">
              {visibleActiveAlerts.length === 0 ? (
                <motion.div
                  initial={{ opacity: 0 }}
                  animate={{ opacity: 1 }}
                  className="flex flex-col items-center justify-center py-16 text-center"
                >
                  <div className="mb-4 flex h-20 w-20 items-center justify-center rounded-full bg-emerald-100 dark:bg-emerald-900/30">
                    <CheckCircle size={40} className="text-emerald-600 dark:text-emerald-400" />
                  </div>
                  <p className="text-lg font-medium text-foreground">
                    {language === 'bn' ? 'সব ঠিক আছে!' : 'All Clear!'}
                  </p>
                  <p className="mt-2 text-sm text-muted-foreground">
                    {language === 'bn' 
                      ? 'কোনো সতর্কতা নেই — খামার স্বাভাবিক চলছে' 
                      : 'No alerts — farm is running normally'}
                  </p>
                </motion.div>
              ) : (
                <div className="space-y-5">
                  {/* CRITICAL (Red) */}
                  {critical.length > 0 && (
                    <div>
                      <div className="flex items-center gap-2 mb-2">
                        <AlertCircle size={14} className="text-red-500" />
                        <h3 className="text-xs font-semibold uppercase tracking-wider text-red-600 dark:text-red-400">
                          {language === 'bn' ? 'জরুরি — দ্রুত দেখুন' : 'Critical — Act Now'}
                        </h3>
                      </div>
                      <div className="space-y-3">
                        <AnimatePresence>
                          {critical.map(alert => (
                            <IndustrialAlertCard key={alert.id} alert={alert} onAcknowledge={handleAcknowledge} />
                          ))}
                        </AnimatePresence>
                      </div>
                    </div>
                  )}

                  {/* WARNING (Yellow) */}
                  {attention.length > 0 && (
                    <div>
                      <div className="flex items-center gap-2 mb-2">
                        <Eye size={14} className="text-amber-500" />
                        <h3 className="text-xs font-semibold uppercase tracking-wider text-amber-600 dark:text-amber-400">
                          {language === 'bn' ? 'দেখে নিন — খামার নিরাপদ' : 'Check — Farm is Safe'}
                        </h3>
                      </div>
                      <div className="space-y-3">
                        <AnimatePresence>
                          {attention.map(alert => (
                            <IndustrialAlertCard key={alert.id} alert={alert} onAcknowledge={handleAcknowledge} />
                          ))}
                        </AnimatePresence>
                      </div>
                    </div>
                  )}

                  {/* SAFE INFO (Blue) */}
                  {safeInfo.length > 0 && (
                    <div>
                      <div className="flex items-center gap-2 mb-2">
                        <ShieldCheck size={14} className="text-blue-500" />
                        <h3 className="text-xs font-semibold uppercase tracking-wider text-blue-600 dark:text-blue-400">
                          {language === 'bn' ? 'তথ্য — সিস্টেম নিজে সামলেছে' : 'Info — Auto-Handled'}
                        </h3>
                      </div>
                      <div className="space-y-3">
                        <AnimatePresence>
                          {safeInfo.map(alert => (
                            <IndustrialAlertCard key={alert.id} alert={alert} onAcknowledge={handleAcknowledge} />
                          ))}
                        </AnimatePresence>
                      </div>
                    </div>
                  )}
                </div>
              )}

              {/* Farmer confidence footer */}
              <div className="mt-6 rounded-xl bg-emerald-50 dark:bg-emerald-950/30 border border-emerald-200 dark:border-emerald-800 px-4 py-3 text-center">
                <p className="text-xs font-medium text-emerald-700 dark:text-emerald-300">
                  {language === 'bn' 
                    ? '🛡️ বেশিরভাগ সমস্যা সিস্টেম নিজেই ঠিক করে'
                    : '🛡️ Most issues are auto-resolved by the system'}
                </p>
              </div>
            </TabsContent>

            <TabsContent value="history">
              <AlertTimeline alerts={resolvedAlerts} />
              
              {/* Footer for history tab too */}
              <div className="mt-6 rounded-xl bg-muted/30 border border-border px-4 py-3 text-center">
                <p className="text-xs font-medium text-muted-foreground">
                  {language === 'bn' 
                    ? '🛡️ বেশিরভাগ সমস্যা সিস্টেম নিজেই ঠিক করে'
                    : '🛡️ Most issues are auto-resolved by the system'}
                </p>
              </div>
            </TabsContent>

            <TabsContent value="delivery">
              <AlertDeliveryHistoryTab />
            </TabsContent>
          </Tabs>
        </motion.div>
      </main>

      <BottomNav />
    </div>
  );
}
