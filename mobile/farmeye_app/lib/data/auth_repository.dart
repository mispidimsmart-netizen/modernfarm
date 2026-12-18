import 'package:supabase_flutter/supabase_flutter.dart';
import '../domain/auth/phone_identifier.dart';
import 'local_storage_service.dart';

class AuthRepository {
  AuthRepository(this._client, this._storage);

  final SupabaseClient _client;
  final LocalStorageService _storage;

  Session? get currentSession => _client.auth.currentSession;
  User? get currentUser => _client.auth.currentUser;
  Stream<AuthState> get onAuthStateChange => _client.auth.onAuthStateChange;

  Future<void> signIn(String identifier, String password) async {
    final trimmed = identifier.trim();
    final isPhone = isPhoneIdentifier(trimmed);
    final primaryEmail = isPhone ? phoneToSyntheticEmail(trimmed) : trimmed;

    try {
      await _client.auth.signInWithPassword(email: primaryEmail, password: password);
      return;
    } on AuthException catch (e) {
      if (!e.message.contains('Invalid login credentials')) rethrow;
      // Fallback lookup via Edge Function (handles legacy synthetic emails)
      final body = isPhone ? {'phone': trimmed} : {'email': trimmed};
      try {
        final res = await _client.functions.invoke('lookup-login-identifier', body: body);
        final data = res.data;
        final resolved = data is Map ? data['email']?.toString() : null;
        if (resolved != null && resolved.isNotEmpty && resolved != primaryEmail) {
          await _client.auth.signInWithPassword(email: resolved, password: password);
          return;
        }
      } catch (_) {}
      rethrow;
    }
  }

  Future<void> signOut() async {
    try {
      await _client.auth.signOut();
    } finally {
      await _storage.clearSessionData();
    }
  }
}
