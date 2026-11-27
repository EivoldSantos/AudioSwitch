import { Component, type ErrorInfo, type ReactNode } from "react";
import { logEvent } from "./log";

type Props = { children: ReactNode };
type State = { error: string | null };

export class ErrorBoundary extends Component<Props, State> {
  state: State = { error: null };

  static getDerivedStateFromError(error: Error): State {
    return { error: error.message || "Unexpected error" };
  }

  componentDidCatch(error: Error, info: ErrorInfo): void {
    console.error(error, info.componentStack);
    logEvent("CRITICAL", "ui", "error-boundary", error.message, {
      stack: error.stack,
      componentStack: info.componentStack,
    });
  }

  render(): ReactNode {
    if (!this.state.error) return this.props.children;
    return <main className="welcome">
      <h1>AudioSwitch</h1>
      <p role="alert">{this.state.error}</p>
      <div className="actions">
        <button type="button" className="primary" onClick={() => this.setState({ error: null })}>Tentar de novo / Retry</button>
        <button type="button" onClick={() => window.location.reload()}>Restaurar / Restore</button>
      </div>
    </main>;
  }
}
