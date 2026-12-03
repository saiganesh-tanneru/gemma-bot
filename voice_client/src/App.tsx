import React, { useRef, useEffect } from 'react';
import { useVoiceAssistant } from './hooks/useVoiceAssistant';
import { StatusBadge } from './components/StatusBadge';
import { LatencyHud } from './components/LatencyHud';
import { PhoneCall, PhoneOff, Sparkles, ShieldCheck, Cpu, Mic } from 'lucide-react';

export const App: React.FC = () => {
  const {
    state,
    isConnected,
    messages,
    telemetry,
    micVolume,
    error,
    reminders,
    activeReminder,
    actOnReminder,
    startCall,
    stopCall,
  } = useVoiceAssistant();

  const chatEndRef = useRef<HTMLDivElement>(null);

  useEffect(() => {
    chatEndRef.current?.scrollIntoView({ behavior: 'smooth' });
  }, [messages]);

  // Dynamic orb scaling based on mic volume when listening
  const volumeScale = isConnected && state === 'LISTENING' ? 1 + (micVolume / 100) * 0.45 : 1;

  return (
    <div className="container">
      {/* Header */}
      <header className="header">
        <div className="brand">
          <div className="brand-logo">
            <Sparkles className="w-5 h-5 text-indigo-400" />
          </div>
          <div>
            <h1 className="brand-title">Gemma-Bot Voice</h1>
            <p className="brand-subtitle">Real-Time Conversational Voice Companion (Sarvam AI)</p>
          </div>
        </div>

        <div className="chips">
          <span className="chip">
            <Cpu className="w-3.5 h-3.5 text-indigo-400" /> Silero VAD + Webots
          </span>
          <span className="chip">
            <ShieldCheck className="w-3.5 h-3.5 text-emerald-400" /> Telugu / English / Tanglish
          </span>
          <span className="chip">
            <Sparkles className="w-3.5 h-3.5 text-purple-400" /> Sarvam AI
          </span>
        </div>
      </header>

      {/* Main Interactive Stage */}
      <main className="stage">
        {/* State Badge */}
        <div style={{ marginBottom: '1.5rem', display: 'flex', alignItems: 'center', gap: '0.75rem' }}>
          <StatusBadge state={state} />
          {isConnected && (
            <div
              style={{
                display: 'inline-flex',
                alignItems: 'center',
                gap: '0.4rem',
                fontSize: '0.75rem',
                padding: '0.35rem 0.65rem',
                borderRadius: '9999px',
                background: micVolume > 5 ? 'rgba(16, 185, 129, 0.15)' : 'rgba(255, 255, 255, 0.05)',
                color: micVolume > 5 ? '#34d399' : '#71717a',
                border: '1px solid rgba(255, 255, 255, 0.08)',
                transition: 'all 0.15s ease',
              }}
            >
              <Mic className="w-3.5 h-3.5" />
              <span>Mic: {micVolume}%</span>
            </div>
          )}
        </div>

        {/* Central Glowing Orb & Toggle Button */}
        <div className="orb-wrapper" style={{ transform: `scale(${volumeScale})`, transition: 'transform 0.1s ease-out' }}>
          <div
            className={`orb-glow ${
              isConnected
                ? state === 'SPEAKING'
                  ? 'orb-speaking'
                  : state === 'THINKING' || state === 'TRANSCRIBING'
                  ? 'orb-thinking'
                  : state === 'INTERRUPTED'
                  ? 'orb-interrupted'
                  : 'orb-listening'
                : 'orb-idle'
            }`}
          />
          <button
            onClick={isConnected ? stopCall : startCall}
            className={`call-button ${isConnected ? 'call-active' : 'call-start'}`}
            title={isConnected ? 'End Call' : 'Start Hands-Free Call'}
          >
            {isConnected ? (
              <PhoneOff className="w-8 h-8 text-rose-300" />
            ) : (
              <PhoneCall className="w-8 h-8 text-white" />
            )}
          </button>
        </div>

        {/* Call Status Description */}
        <div className="call-info">
          <h2 className="call-status">
            {isConnected ? 'Hands-Free Call Active' : 'Ready to Connect'}
          </h2>
          <p className="call-hint">
            {isConnected
              ? 'Speak naturally at any time. Barge in anytime while the AI is talking to interrupt.'
              : 'Click to start continuous conversational voice (No Push-To-Talk).'}
          </p>
        </div>

        {/* Telemetry HUD */}
        <div style={{ width: '100%', marginTop: '0.5rem', marginBottom: '1.5rem' }}>
          <LatencyHud telemetry={telemetry} />
        </div>

        {/* Error Alert */}
        {error && (
          <div className="error-banner">
            <span>{error}</span>
          </div>
        )}

        {/* Active / Pending Reminders Strip */}
        {(activeReminder || reminders.length > 0) && (
          <div
            style={{
              width: '100%',
              marginBottom: '1rem',
              padding: '0.75rem 1rem',
              borderRadius: '0.75rem',
              background: activeReminder ? 'rgba(250, 204, 21, 0.12)' : 'rgba(255, 255, 255, 0.04)',
              border: activeReminder ? '1px solid rgba(250, 204, 21, 0.4)' : '1px solid rgba(255, 255, 255, 0.08)',
              fontSize: '0.85rem',
            }}
          >
            <div style={{ fontWeight: 600, marginBottom: '0.35rem', color: activeReminder ? '#fde047' : '#a5f3fc' }}>
              {activeReminder ? `Reminder Due: ${activeReminder.title}` : `Reminders (${reminders.length})`}
            </div>
            {reminders.slice(0, 3).map((r) => (
              <div
                key={r.id}
                style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', gap: '0.5rem', marginTop: '0.25rem' }}
              >
                <span>{r.title}</span>
                <span style={{ display: 'flex', gap: '0.35rem' }}>
                  <button
                    onClick={() => actOnReminder(r.id, 'snooze')}
                    style={{ fontSize: '0.7rem', padding: '0.15rem 0.45rem', borderRadius: '0.35rem', cursor: 'pointer' }}
                  >
                    +5m
                  </button>
                  <button
                    onClick={() => actOnReminder(r.id, 'dismiss')}
                    style={{ fontSize: '0.7rem', padding: '0.15rem 0.45rem', borderRadius: '0.35rem', cursor: 'pointer' }}
                  >
                    Done
                  </button>
                </span>
              </div>
            ))}
          </div>
        )}

        {/* Live Conversation Transcript Feed */}
        <div className="transcript-box">
          <div className="transcript-header">
            <span>Real-Time Transcript</span>
            <span className="transcript-badge">
              {messages.length} turn{messages.length === 1 ? '' : 's'}
            </span>
          </div>

          <div className="transcript-list">
            {messages.length === 0 ? (
              <div className="transcript-empty">
                {isConnected
                  ? 'Listening to your voice... Say "Hello!" or ask a question.'
                  : 'No conversation turns yet. Click the call button above to begin.'}
              </div>
            ) : (
              messages.map((msg) => (
                <div
                  key={msg.id}
                  className={`message-bubble ${
                    msg.role === 'user' ? 'message-user' : 'message-assistant'
                  }`}
                >
                  <div className="message-sender">
                    {msg.role === 'user' ? 'You' : 'Gemma-Bot (Sarvam)'}
                    {msg.language && (
                      <span style={{ marginLeft: '0.4rem', opacity: 0.7, textTransform: 'uppercase', fontSize: '0.65rem' }}>
                        [{msg.language}]
                      </span>
                    )}
                  </div>
                  <div className="message-text">{msg.text}</div>
                </div>
              ))
            )}
            <div ref={chatEndRef} />
          </div>
        </div>
      </main>
    </div>
  );
};
