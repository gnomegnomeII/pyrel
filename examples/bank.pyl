class Account:
    def __init__(self, owner, balance):
        self.owner = owner
        self.balance = balance
    def deposit(self, amount):
        self.balance = self.balance + amount
    def withdraw(self, amount):
        if amount > self.balance:
            print("insufficient funds")
            return False
        self.balance = self.balance - amount
        return True
    def describe(self):
        print(self.owner, "has", self.balance)

a = Account("Ada", 100)
a.deposit(50)
a.withdraw(30)
a.describe()
